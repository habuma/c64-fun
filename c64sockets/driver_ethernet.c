// Ethernet cartridge driver (RR-Net: CS8900A chip) with a very small TCP/IP
// stack: ARP, IPv4, DHCP and one TCP client connection. Build with
// -dNET_ETHERNET.
//
// NOT YET TESTED ON HARDWARE OR IN VICE, only against a model on a computer.
//
// Limits: the address comes from DHCP; there is no DNS, so hosts must be
// dotted addresses; one unacknowledged segment at a time; out of order
// segments are dropped for the sender to repeat.
//
// Register use follows the CS8900A, as laid out on RR-Net.
#include <stdint.h>
#include <string.h>
#include "driver_ethernet.h"

// The host test defines these to run against a model
#ifndef ETH_HOST_TEST
#define ETH_REG(o)        (*(volatile char*)(0xde00 + (o)))
#define ETH_IN(o)         ETH_REG(o)
#define ETH_OUT(o, v)     (ETH_REG(o) = (v))
#define ETH_JIFFY()       (*(volatile char*)0x00a2)
#endif

// Register offsets
#define R_CONFIG   0x01      // RR-Net: bit 0 enables the chip
#define R_PPPTR    0x02
#define R_PPDATA   0x04
#define R_RXTX     0x08
#define R_TXCMD    0x0c
#define R_TXLEN    0x0e

// Locally administered MAC address
static const char my_mac[6] = { 0x02, 0xc6, 0x40, 0x00, 0x00, 0x01 };

#define FRAME_MAX  600
#define MSS        512       // largest TCP payload sent or accepted

static char frame[FRAME_MAX];          // received frame
static char out[FRAME_MAX];            // frame being built
static char rxdata[MSS];
static int  rxlen, rxpos;

static char my_ip[4], netmask[4], gateway[4];
static char peer_ip[4], peer_mac[6];

// DHCP
static char offered_ip[4], server_ip[4];
static char dhcp_got;                   // message type received
static const char xid[4] = { 0x43, 0x36, 0x34, 0x01 };

// ARP
static char arp_ip[4], arp_mac[6];
static char arp_found;

// TCP
#define TCP_CLOSED    0
#define TCP_SYN_SENT  1
#define TCP_OPEN      2

#define F_FIN 0x01
#define F_SYN 0x02
#define F_RST 0x04
#define F_PSH 0x08
#define F_ACK 0x10

static char     tcp_state;
static char     peer_closed;
static unsigned my_port, peer_port;
static uint32_t snd_next, snd_acked, rcv_next;
static unsigned ident;

// ---- timing ----

static char timer_last;
static int  timer_left;

static void timer_start(int ticks)
{
    timer_left = ticks;
    timer_last = ETH_JIFFY();
}

static int timer_expired(void)
{
    char now = ETH_JIFFY();
    timer_left -= (char)(now - timer_last);
    timer_last = now;
    return timer_left <= 0;
}

// ---- bytes in network order ----

static void put16(char* p, unsigned v) { p[0] = v >> 8; p[1] = v & 0xff; }
static unsigned get16(const char* p) { return ((unsigned)(char)p[0] << 8) | (char)p[1]; }

static void put32(char* p, uint32_t v)
{
    put16(p, v >> 16);
    put16(p + 2, v & 0xffff);
}

static uint32_t get32(const char* p)
{
    return ((uint32_t)get16(p) << 16) | get16(p + 2);
}

// Internet checksum, continued from sum
static uint32_t add_sum(uint32_t sum, const char* p, int len)
{
    int i;
    for (i = 0; i + 1 < len; i += 2)
        sum += get16(p + i);
    if (i < len)
        sum += (unsigned)(char)p[i] << 8;
    return sum;
}

static unsigned fold_sum(uint32_t sum)
{
    while (sum >> 16)
        sum = (sum & 0xffff) + (sum >> 16);
    return ~sum & 0xffff;
}

// ---- chip ----

static void pp_select(unsigned reg)
{
    ETH_OUT(R_PPPTR, reg & 0xff);
    ETH_OUT(R_PPPTR + 1, reg >> 8);
}

static void pp_write(unsigned reg, unsigned v)
{
    pp_select(reg);
    ETH_OUT(R_PPDATA, v & 0xff);
    ETH_OUT(R_PPDATA + 1, v >> 8);
}

static unsigned pp_read(unsigned reg)
{
    pp_select(reg);
    char lo = ETH_IN(R_PPDATA);
    char hi = ETH_IN(R_PPDATA + 1);
    return (unsigned)lo | ((unsigned)hi << 8);
}

static int chip_init(void)
{
    ETH_OUT(R_CONFIG, ETH_IN(R_CONFIG) | 0x01);
    if (pp_read(0x0000) != 0x630e)              // Crystal Semiconductor ID
        return 0;

    pp_write(0x0114, 0x0040);                   // reset
    timer_start(30);
    while (pp_read(0x0114) & 0x0040)
        if (timer_expired())
            return 0;

    pp_write(0x0104, 0x0d05);                   // our frames and broadcasts
    for (char i = 0; i < 6; i += 2)
        pp_write(0x0158 + i, (unsigned)my_mac[i] | ((unsigned)my_mac[i + 1] << 8));
    pp_write(0x0112, 0x00d3);                   // receive and transmit on
    return 1;
}

static void chip_send(int len)
{
    if (len < 60)
    {
        memset(out + len, 0, 60 - len);
        len = 60;
    }
    ETH_OUT(R_TXCMD, 0xc9);
    ETH_OUT(R_TXCMD + 1, 0x00);
    ETH_OUT(R_TXLEN, len & 0xff);
    ETH_OUT(R_TXLEN + 1, len >> 8);

    timer_start(30);
    while (!(pp_read(0x0138) & 0x0100))         // room for the frame?
        if (timer_expired())
            return;

    for (int i = 0; i < len; i += 2)
    {
        ETH_OUT(R_RXTX, out[i]);
        ETH_OUT(R_RXTX + 1, i + 1 < len ? out[i + 1] : 0);
    }
}

// Read a received frame into frame[]. Returns its length, or 0.
static int chip_receive(void)
{
    if (!(pp_read(0x0124) & 0x0d00))
        return 0;

    char skip;
    skip = ETH_IN(R_RXTX + 1);                  // status, not needed
    skip = ETH_IN(R_RXTX);
    char hi = ETH_IN(R_RXTX + 1);
    char lo = ETH_IN(R_RXTX);
    unsigned len = ((unsigned)hi << 8) | lo;

    if (len > FRAME_MAX)
    {
        pp_write(0x0102, pp_read(0x0102) | 0x0040);   // discard
        return 0;
    }
    for (unsigned i = 0; i < len; i += 2)
    {
        char a = ETH_IN(R_RXTX);
        char b = ETH_IN(R_RXTX + 1);
        frame[i] = a;
        if (i + 1 < len)
            frame[i + 1] = b;
    }
    return len;
}

// ---- ARP ----

static void eth_header(const char* to, unsigned type)
{
    memcpy(out, to, 6);
    memcpy(out + 6, my_mac, 6);
    put16(out + 12, type);
}

static const char broadcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

static void arp_send(unsigned op, const char* to_mac, const char* to_ip)
{
    eth_header(op == 1 ? broadcast : to_mac, 0x0806);
    char* a = out + 14;
    put16(a, 1);                    // Ethernet
    put16(a + 2, 0x0800);           // IPv4
    a[4] = 6;
    a[5] = 4;
    put16(a + 6, op);
    memcpy(a + 8, my_mac, 6);
    memcpy(a + 14, my_ip, 4);
    if (op == 1)
        memset(a + 18, 0, 6);
    else
        memcpy(a + 18, to_mac, 6);
    memcpy(a + 24, to_ip, 4);
    chip_send(42);
}

static void arp_input(int len)
{
    const char* a = frame + 14;
    if (len < 42)
        return;
    if (get16(a + 6) == 2 && !memcmp(a + 14, arp_ip, 4))
    {
        memcpy(arp_mac, a + 8, 6);
        arp_found = 1;
    }
    else if (get16(a + 6) == 1 && !memcmp(a + 24, my_ip, 4))
    {
        char mac[6], ip[4];
        memcpy(mac, a + 8, 6);
        memcpy(ip, a + 14, 4);
        arp_send(2, mac, ip);
    }
}

// ---- IP ----

// Fill in the IPv4 header for len bytes of payload already at out + 34
static void ip_send(const char* to_mac, const char* to_ip, char protocol, int len)
{
    eth_header(to_mac, 0x0800);
    char* ip = out + 14;
    ip[0] = 0x45;
    ip[1] = 0;
    put16(ip + 2, len + 20);
    put16(ip + 4, ident++);
    put16(ip + 6, 0x4000);          // don't fragment
    ip[8] = 64;
    ip[9] = protocol;
    put16(ip + 10, 0);
    memcpy(ip + 12, my_ip, 4);
    memcpy(ip + 16, to_ip, 4);
    put16(ip + 10, fold_sum(add_sum(0, ip, 20)));
    chip_send(len + 34);
}

// ---- TCP ----

static uint32_t pseudo_sum(const char* src, const char* dst, int len)
{
    return add_sum(add_sum(6 + (uint32_t)len, src, 4), dst, 4);
}

static void tcp_send(char flags, uint32_t seq, const char* data, int len)
{
    char* t = out + 34;
    char header = 20;

    put16(t, my_port);
    put16(t + 2, peer_port);
    put32(t + 4, seq);
    put32(t + 8, (flags & F_ACK) ? rcv_next : 0);
    if (flags & F_SYN)              // tell the other side our segment size
    {
        t[20] = 2;
        t[21] = 4;
        put16(t + 22, MSS);
        header = 24;
    }
    t[12] = (header / 4) << 4;
    t[13] = flags;
    put16(t + 14, rxpos == rxlen ? MSS : 0);
    put16(t + 16, 0);
    put16(t + 18, 0);
    if (len)
        memcpy(t + header, data, len);
    put16(t + 16, fold_sum(add_sum(pseudo_sum(my_ip, peer_ip, header + len),
                                   t, header + len)));
    ip_send(peer_mac, peer_ip, 6, header + len);
}

static void tcp_input(const char* ip, const char* t, int len)
{
    if (tcp_state == TCP_CLOSED || len < 20)
        return;
    if (memcmp(ip + 12, peer_ip, 4) || get16(t) != peer_port || get16(t + 2) != my_port)
        return;
    if (fold_sum(add_sum(pseudo_sum(ip + 12, ip + 16, len), t, len)) != 0)
        return;

    int header = ((char)t[12] >> 4) * 4;
    if (header < 20 || header > len)
        return;
    char flags = t[13];
    uint32_t seq = get32(t + 4);
    uint32_t ack = get32(t + 8);

    if (flags & F_RST)
    {
        tcp_state = TCP_CLOSED;
        peer_closed = 1;
        return;
    }
    if ((flags & F_ACK) && ack == snd_next)
        snd_acked = ack;

    if (tcp_state == TCP_SYN_SENT)
    {
        if ((flags & (F_SYN | F_ACK)) == (F_SYN | F_ACK) && ack == snd_next)
        {
            rcv_next = seq + 1;
            tcp_state = TCP_OPEN;
            tcp_send(F_ACK, snd_next, 0, 0);
        }
        return;
    }

    int n = len - header;
    char reply = n > 0 || (flags & (F_FIN | F_SYN));

    if (seq == rcv_next)
    {
        char all = 1;
        if (n > 0)
        {
            if (rxpos == rxlen)             // buffer free
            {
                if (n > MSS)
                {
                    n = MSS;
                    all = 0;
                }
                memcpy(rxdata, t + header, n);
                rxpos = 0;
                rxlen = n;
                rcv_next += n;
            }
            else
                all = 0;
        }
        if ((flags & F_FIN) && all)
        {
            rcv_next += 1;
            peer_closed = 1;
        }
    }
    if (reply)
        tcp_send(F_ACK, snd_next, 0, 0);
}

// ---- DHCP ----

static void dhcp_input(const char* d, int len)
{
    if (len < 241 || d[0] != 2 || memcmp(d + 4, xid, 4) || memcmp(d + 28, my_mac, 6))
        return;

    char type = 0;
    char mask[4] = { 255, 255, 255, 0 };
    char router[4] = { 0, 0, 0, 0 };
    char server[4] = { 0, 0, 0, 0 };

    int i = 240;
    while (i < len && (char)d[i] != 255)
    {
        char opt = d[i];
        if (opt == 0)
        {
            i++;
            continue;
        }
        if (i + 1 >= len)
            break;
        char n = d[i + 1];
        if (i + 2 + n > len)
            break;
        const char* v = d + i + 2;
        if (opt == 53)
            type = v[0];
        else if (opt == 1 && n >= 4)
            memcpy(mask, v, 4);
        else if (opt == 3 && n >= 4)
            memcpy(router, v, 4);
        else if (opt == 54 && n >= 4)
            memcpy(server, v, 4);
        i += 2 + n;
    }

    if (type == 2)
    {
        memcpy(offered_ip, d + 16, 4);
        memcpy(server_ip, server, 4);
    }
    else if (type == 5)
    {
        memcpy(my_ip, d + 16, 4);
        memcpy(netmask, mask, 4);
        memcpy(gateway, router, 4);
    }
    dhcp_got = type;
}

static void dhcp_send(char type)
{
    static const char zero[4] = { 0, 0, 0, 0 };
    char* u = out + 34;
    char* d = u + 8;

    memset(d, 0, 300);
    d[0] = 1;                       // request
    d[1] = 1;
    d[2] = 6;
    memcpy(d + 4, xid, 4);
    d[10] = 0x80;                   // reply by broadcast
    memcpy(d + 28, my_mac, 6);
    d[236] = 99; d[237] = 130; d[238] = 83; d[239] = 99;

    int i = 240;
    d[i++] = 53; d[i++] = 1; d[i++] = type;
    if (type == 3)
    {
        d[i++] = 50; d[i++] = 4; memcpy(d + i, offered_ip, 4); i += 4;
        d[i++] = 54; d[i++] = 4; memcpy(d + i, server_ip, 4); i += 4;
    }
    d[i++] = 55; d[i++] = 2; d[i++] = 1; d[i++] = 3;    // want mask and router
    d[i++] = 255;

    put16(u, 68);
    put16(u + 2, 67);
    put16(u + 4, 308);
    put16(u + 6, 0);                // no UDP checksum

    memcpy(my_ip, zero, 4);
    ip_send(broadcast, (const char*)broadcast, 17, 308);
}

// ---- input ----

// Handle at most one received frame
static void poll(void)
{
    int len = chip_receive();
    if (len < 34)
        return;

    unsigned type = get16(frame + 12);
    if (type == 0x0806)
    {
        arp_input(len);
        return;
    }
    if (type != 0x0800)
        return;

    const char* ip = frame + 14;
    int header = ((char)ip[0] & 0x0f) * 4;
    int total = get16(ip + 2);
    if (header < 20 || total < header || total > len - 14 || (get16(ip + 6) & 0x3fff))
        return;

    const char* payload = ip + header;
    int n = total - header;

    if (ip[9] == 17 && n >= 8 && get16(payload + 2) == 68)
        dhcp_input(payload + 8, n - 8);
    else if (ip[9] == 6 && !memcmp(ip + 16, my_ip, 4))
        tcp_input(ip, payload, n);
}

static int dhcp_exchange(char send, char expect)
{
    for (char attempt = 0; attempt < 4; attempt++)
    {
        dhcp_got = 0;
        dhcp_send(send);
        timer_start(120);
        do {
            // poll uses its own timers only when it sends, so save ours
            int left = timer_left;
            char last = timer_last;
            poll();
            timer_left = left;
            timer_last = last;
            if (dhcp_got == expect)
                return 1;
        } while (!timer_expired());
    }
    return 0;
}

// Poll until *flag is nonzero or ticks pass
static int wait_for(const char* flag, int ticks)
{
    char last = ETH_JIFFY();
    for (;;)
    {
        poll();
        if (*flag)
            return 1;
        char now = ETH_JIFFY();
        ticks -= (char)(now - last);
        last = now;
        if (ticks <= 0)
            return 0;
    }
}

// Send a segment until it is acknowledged
static int send_reliably(char flags, const char* data, int len)
{
    uint32_t seq = snd_next;
    snd_next += len + ((flags & (F_SYN | F_FIN)) ? 1 : 0);

    for (char attempt = 0; attempt < 8; attempt++)
    {
        tcp_send(flags, seq, data, len);

        char last = ETH_JIFFY();
        int ticks = 60;
        while (ticks > 0)
        {
            poll();
            if (snd_acked == snd_next)
                return 1;
            if (tcp_state == TCP_CLOSED)
                return 0;
            char now = ETH_JIFFY();
            ticks -= (char)(now - last);
            last = now;
        }
    }
    return 0;
}

// "a.b.c.d" to 4 bytes
static int parse_ip(const char* s, char* ip)
{
    for (char i = 0; i < 4; i++)
    {
        unsigned v = 0;
        char digits = 0;
        while (*s >= '0' && *s <= '9' && digits < 3)
        {
            v = v * 10 + (*s++ - '0');
            digits++;
        }
        if (!digits || v > 255)
            return 0;
        ip[i] = v;
        if (i < 3 && *s++ != '.')
            return 0;
    }
    return *s == 0;
}

// ---- driver interface ----

static int eth_detect(void)
{
    tcp_state = TCP_CLOSED;
    memset(my_ip, 0, 4);
    if (!chip_init())
        return 0;
    return dhcp_exchange(1, 2) && dhcp_exchange(3, 5);
}

static int eth_connect(const char* host, unsigned port)
{
    if (!parse_ip(host, peer_ip))
        return NET_EINVAL;

    // On another network? Then frames go to the gateway.
    char local = 1;
    for (char i = 0; i < 4; i++)
        if ((peer_ip[i] ^ my_ip[i]) & netmask[i])
            local = 0;
    memcpy(arp_ip, local ? peer_ip : gateway, 4);

    arp_found = 0;
    for (char attempt = 0; attempt < 4 && !arp_found; attempt++)
    {
        arp_send(1, 0, arp_ip);
        wait_for(&arp_found, 60);
    }
    if (!arp_found)
        return NET_ECONN;
    memcpy(peer_mac, arp_mac, 6);

    peer_port = port;
    my_port = 49152 + (((unsigned)ETH_JIFFY() << 4) + (ident & 15));
    snd_next = ((uint32_t)ETH_JIFFY() << 16) + ident;
    snd_acked = snd_next;
    rcv_next = 0;
    rxlen = rxpos = 0;
    peer_closed = 0;
    tcp_state = TCP_SYN_SENT;

    if (!send_reliably(F_SYN, 0, 0) || tcp_state != TCP_OPEN)
    {
        tcp_state = TCP_CLOSED;
        return NET_ECONN;
    }
    return NET_OK;
}

static int eth_write(const char* buf, int len)
{
    int done = 0;
    while (done < len)
    {
        if (tcp_state != TCP_OPEN)
            return NET_ECONN;
        int n = len - done;
        if (n > MSS)
            n = MSS;
        if (!send_reliably(F_ACK | F_PSH, buf + done, n))
            return NET_ECONN;
        done += n;
    }
    return done;
}

static int eth_read(char* buf, int len)
{
    char last = ETH_JIFFY();
    int ticks = net_read_ticks;

    while (rxpos == rxlen)
    {
        if (peer_closed || tcp_state != TCP_OPEN)
            return NET_ECONN;
        poll();
        char now = ETH_JIFFY();
        ticks -= (char)(now - last);
        last = now;
        if (ticks <= 0 && rxpos == rxlen)
            return NET_ETIMEDOUT;
    }

    int n = rxlen - rxpos;
    if (n > len)
        n = len;
    memcpy(buf, rxdata + rxpos, n);
    rxpos += n;
    if (rxpos == rxlen && tcp_state == TCP_OPEN)
        tcp_send(F_ACK, snd_next, 0, 0);        // there is room again
    return n;
}

static int eth_close(void)
{
    if (tcp_state == TCP_OPEN)
    {
        rxpos = rxlen;
        send_reliably(F_ACK | F_FIN, 0, 0);
        if (!peer_closed)
            wait_for(&peer_closed, 60);
    }
    tcp_state = TCP_CLOSED;
    return NET_OK;
}

const struct net_driver ethernet_driver = {
    "ETHERNET",
    eth_detect,
    eth_connect,
    eth_write,
    eth_read,
    eth_close,
};

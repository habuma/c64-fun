// Runs driver_ethernet.c on your computer against a model of the chip and of
// the other end of the network (DHCP server, ARP and a TCP server). It checks
// the driver's own logic, not real hardware or a real network.
//
//   cc -funsigned-char -Wno-unknown-pragmas -o ethernet_test ethernet_test.c && ./ethernet_test
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

static unsigned char model_in(int o);
static void model_out(int o, unsigned char v);
static unsigned char model_jiffy(void);
#define ETH_HOST_TEST
#define ETH_IN(o)      model_in(o)
#define ETH_OUT(o, v)  model_out((o), (v))
#define ETH_JIFFY()    model_jiffy()
#include "../driver_ethernet.c"

int net_read_ticks = 600;

// ---- chip model ----
static unsigned char regs[16], jiffy_count;
static unsigned long jiffy_calls;
static unsigned char queue[32][700];
static int qlen[32], qhead, qtail;
static unsigned char rx[704], tx[700];
static int rxi, txn, txi, present = 1;

// ---- peer model ----
static const unsigned char peer_hw[6] = { 2, 9, 9, 9, 9, 9 };
static const unsigned char srv[4] = { 192, 168, 1, 10 };
static const unsigned char cli[4] = { 192, 168, 1, 55 };
static uint32_t pseq, pexpect;
static unsigned cport;
static unsigned char got[3000];
static int gotn, drop_data, fins;

static unsigned char model_jiffy(void) { if (++jiffy_calls % 8 == 0) jiffy_count++; return jiffy_count; }

static void deliver(const unsigned char* f, int n)
{
    memcpy(queue[qtail % 32], f, n);
    qlen[qtail % 32] = n < 60 ? 60 : n;
    qtail++;
}

static void ip_frame(const unsigned char* src, const unsigned char* dst, int proto,
                     const unsigned char* body, int n)
{
    unsigned char f[700] = {0};
    memcpy(f, my_mac, 6); memcpy(f + 6, peer_hw, 6); f[12] = 8;
    unsigned char* ip = f + 14;
    ip[0] = 0x45; put16((char*)ip + 2, n + 20); ip[8] = 64; ip[9] = proto;
    memcpy(ip + 12, src, 4); memcpy(ip + 16, dst, 4);
    put16((char*)ip + 10, fold_sum(add_sum(0, (char*)ip, 20)));
    memcpy(f + 34, body, n);
    deliver(f, 34 + n);
}

static void tcp_from_peer(int flags, const void* data, int n)
{
    unsigned char t[600] = {0};
    put16((char*)t, 8080); put16((char*)t + 2, cport);
    put32((char*)t + 4, pseq); put32((char*)t + 8, pexpect);
    t[12] = 0x50; t[13] = flags; put16((char*)t + 14, 2000);
    memcpy(t + 20, data, n);
    put16((char*)t + 16, fold_sum(add_sum(pseudo_sum((const char*)srv, (const char*)cli, 20 + n), (char*)t, 20 + n)));
    ip_frame(srv, cli, 6, t, 20 + n);
    pseq += n + ((flags & 3) ? 1 : 0);
}

static void peer_receives(const unsigned char* f, int len)
{
    assert(len >= 60 && !memcmp(f + 6, my_mac, 6));
    if (get16((char*)f + 12) == 0x0806)
    {
        if (get16((char*)f + 20) != 1 || memcmp(f + 38, srv, 4)) return;
        unsigned char a[60] = {0};
        memcpy(a, my_mac, 6); memcpy(a + 6, peer_hw, 6); a[12] = 8; a[13] = 6;
        a[15] = 1; a[16] = 8; a[18] = 6; a[19] = 4; a[21] = 2;
        memcpy(a + 22, peer_hw, 6); memcpy(a + 28, srv, 4);
        memcpy(a + 32, my_mac, 6); memcpy(a + 38, cli, 4);
        deliver(a, 60);
        return;
    }
    const unsigned char* ip = f + 14;
    assert(fold_sum(add_sum(0, (char*)ip, 20)) == 0);
    int n = get16((char*)ip + 2) - 20;
    const unsigned char* p = ip + 20;
    if (ip[9] == 17)
    {
        const unsigned char* d = p + 8;
        int type = d[242];
        unsigned char r[308] = {0};
        put16((char*)r, 67); put16((char*)r + 2, 68); put16((char*)r + 4, 308);
        unsigned char* b = r + 8;
        b[0] = 2; memcpy(b + 4, xid, 4); memcpy(b + 16, cli, 4); memcpy(b + 28, my_mac, 6);
        unsigned char opts[] = { 99,130,83,99, 53,1, type == 1 ? 2 : 5, 1,4,255,255,255,0, 3,4,192,168,1,1, 54,4,192,168,1,1, 255 };
        memcpy(b + 236, opts, sizeof(opts));
        static const unsigned char all[4] = { 255,255,255,255 };
        ip_frame(srv, all, 17, r, 308);
        return;
    }
    assert(ip[9] == 6 && !memcmp(ip + 16, srv, 4));
    assert(fold_sum(add_sum(pseudo_sum((char*)ip + 12, (char*)ip + 16, n), (char*)p, n)) == 0);
    int flags = p[13], header = (p[12] >> 4) * 4, dn = n - header;
    uint32_t seq = get32((char*)p + 4);
    cport = get16((char*)p);
    if (flags & F_SYN) { pexpect = seq + 1; pseq = 0xfffffff0u; tcp_from_peer(F_SYN | F_ACK, "", 0); return; }
    if (dn > 0)
    {
        assert(dn <= MSS);
        if (drop_data) { drop_data--; return; }          // lost on the way
        if (seq == pexpect) { memcpy(got + gotn, p + header, dn); gotn += dn; pexpect += dn; }
        tcp_from_peer(F_ACK, "", 0);
    }
    if (flags & F_FIN) { pexpect = seq + dn + 1; fins++; tcp_from_peer(F_ACK | F_FIN, "", 0); }
}

static unsigned pp(void) { return regs[2] | regs[3] << 8; }

static unsigned char model_in(int o)
{
    if (o == 1) return regs[1];
    if (o == 4 || o == 5)
    {
        static unsigned v;
        if (o == 4)                       // low byte is read first
        {
            v = 0;
            if (pp() == 0) v = present ? 0x630e : 0xffff;
            if (pp() == 0x0138) v = 0x0100;
            if (pp() == 0x0124 && qhead != qtail)
            {
                v = 0x0100;
                int n = qlen[qhead % 32];
                rx[0] = 1; rx[1] = 0; rx[2] = n >> 8; rx[3] = n & 0xff;
                memcpy(rx + 4, queue[qhead % 32], n);
                rxi = 0; qhead++;
            }
        }
        return o == 4 ? v & 0xff : v >> 8;
    }
    if (o == 8 || o == 9)
        return rx[rxi++];
    return 0;
}

static void model_out(int o, unsigned char v)
{
    if (o == 8 || o == 9)
    {
        tx[txi++] = v;
        if (txi >= txn) { if (txi == txn || txi == txn + 1) { peer_receives(tx, txn); txn = 0; txi = 0; } }
        return;
    }
    regs[o] = v;
    if (o == 0x0f) { txn = regs[0x0e] | v << 8; txi = 0; if (txn & 1) txn++; }
}

int main(void)
{
    char buf[700];

    present = 0; assert(!eth_detect()); present = 1;
    assert(eth_detect());
    assert(!memcmp(my_ip, cli, 4) && netmask[2] == 255 && gateway[3] == 1);

    assert(eth_connect("not.an.address", 8080) == NET_EINVAL);
    assert(eth_connect("192.168.1.10", 8080) == NET_OK);

    char big[1300];
    for (int i = 0; i < 1300; i++) big[i] = 'a' + i % 26;
    drop_data = 2;                                      // forces retransmission
    assert(eth_write(big, 1300) == 1300);
    assert(gotn == 1300 && !memcmp(got, big, 1300));

    tcp_from_peer(F_ACK, "HELLO ", 6);
    assert(eth_read(buf, 3) == 3 && !memcmp(buf, "HEL", 3));
    assert(eth_read(buf, 100) == 3 && !memcmp(buf, "LO ", 3));
    tcp_from_peer(F_ACK | F_FIN, "WORLD", 5);           // sequence numbers wrap
    assert(eth_read(buf, 100) == 5 && !memcmp(buf, "WORLD", 5));
    assert(eth_read(buf, 100) == NET_ECONN);
    assert(eth_close() == NET_OK && fins == 1);

    assert(eth_connect("192.168.1.10", 8080) == NET_OK);
    net_read_ticks = 30;
    assert(eth_read(buf, 100) == NET_ETIMEDOUT);
    assert(eth_close() == NET_OK);

    printf("all Ethernet driver tests passed\n");
    return 0;
}

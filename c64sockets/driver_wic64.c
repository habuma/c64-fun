// WiC64 driver (firmware 2.x, "revised" protocol).
//
// Request:  'R', command, length lo, length hi, payload
// Response: status, length lo, length hi, payload
//
// Bytes move through the user port (CIA 2 port B). PA2 gives the direction,
// and the FLAG line acknowledges each byte. The sequence follows the official
// library: https://github.com/WiC64-Team/wic64-library
#include <string.h>
#include "driver_wic64.h"

#define CIA2_PRA   (*(volatile char*)0xdd00)
#define CIA2_PRB   (*(volatile char*)0xdd01)
#define CIA2_DDRA  (*(volatile char*)0xdd02)
#define CIA2_DDRB  (*(volatile char*)0xdd03)
#define CIA2_ICR   (*(volatile char*)0xdd0d)
#define JIFFY      (*(volatile char*)0x00a2)   // low byte of the 60Hz clock

#define CMD_VERSION        0x00
#define CMD_TCP_OPEN       0x21
#define CMD_TCP_READ       0x22
#define CMD_TCP_WRITE      0x23
#define CMD_TCP_CLOSE      0x2e
#define CMD_TCP_AVAILABLE  0x30

#define DETECT_TICKS   60      // 1 second
#define IO_TICKS       600     // 10 seconds

#ifndef WIC64_RXBUF
#define WIC64_RXBUF    1024
#endif

static char rxbuf[WIC64_RXBUF];
static int  rxlen, rxpos;
static char hostport[80];

// Wait for the FLAG acknowledgement. Needs interrupts on for the jiffy clock.
static int handshake(int ticks)
{
    char last = JIFFY;

    while (!(CIA2_ICR & 0x10))
    {
        char now = JIFFY;
        if (now != last)
        {
            last = now;
            if (--ticks == 0)
                return 0;
        }
    }
    return 1;
}

static int send_byte(char b, int ticks)
{
    CIA2_PRB = b;
    return handshake(ticks);
}

// Run one command. Up to size bytes of the response payload go to response.
// Returns the payload length, or a NET_ error.
static int transact(char cmd, const char* payload, int len,
                    char* response, int size, int ticks)
{
    char header[3];
    int  result = NET_ETIMEDOUT;
    volatile char clear;

    clear = CIA2_ICR;               // discard a stale acknowledgement
    CIA2_DDRA |= 0x04;
    CIA2_PRA |= 0x04;               // C64 -> WiC64
    CIA2_DDRB = 0xff;

    if (!send_byte('R', ticks) || !send_byte(cmd, ticks) ||
        !send_byte(len & 0xff, ticks) || !send_byte(len >> 8, ticks))
        goto done;

    for (int i = 0; i < len; i++)
        if (!send_byte(payload[i], ticks))
            goto done;

    CIA2_DDRB = 0x00;
    CIA2_PRA &= ~0x04;              // WiC64 -> C64
    if (!handshake(ticks))
        goto done;
    clear = CIA2_PRB;               // dummy read starts the response

    for (char i = 0; i < 3; i++)
    {
        if (!handshake(ticks))
            goto done;
        header[i] = CIA2_PRB;
    }

    unsigned total = (unsigned)(char)header[1] | ((unsigned)(char)header[2] << 8);

    for (unsigned i = 0; i < total; i++)
    {
        if (!handshake(ticks))
            goto done;
        char b = CIA2_PRB;          // always drain the whole response
        if (i < (unsigned)size)
            response[i] = b;
    }

    if (header[0] != 0)
        result = NET_ECONN;
    else if (total > 0x7fff)
        result = NET_EOVERFLOW;
    else
        result = total;

done:
    CIA2_DDRB = 0x00;
    clear = CIA2_ICR;
    return result;
}

static int wic64_detect(void)
{
    return transact(CMD_VERSION, 0, 0, rxbuf, WIC64_RXBUF, DETECT_TICKS) >= 0;
}

static int wic64_connect(const char* host, unsigned port)
{
    int n = strlen(host);
    if (n == 0 || n > (int)sizeof(hostport) - 7)
        return NET_EINVAL;

    // Build "host:port" in ASCII
    memcpy(hostport, host, n);
    hostport[n++] = 0x3a;

    char digits[5];
    char count = 0;
    do {
        digits[count++] = 0x30 + port % 10;
        port /= 10;
    } while (port);
    while (count)
        hostport[n++] = digits[--count];

    rxlen = rxpos = 0;

    int rc = transact(CMD_TCP_OPEN, hostport, n, rxbuf, 0, IO_TICKS);
    return rc < 0 ? rc : NET_OK;
}

static int wic64_write(const char* buf, int len)
{
    int rc = transact(CMD_TCP_WRITE, buf, len, rxbuf, 0, IO_TICKS);
    return rc < 0 ? rc : len;
}

static int wic64_read(char* buf, int len)
{
    if (rxpos == rxlen)
    {
        // Poll until data arrives, then fetch it into the buffer
        char start = JIFFY;
        int  ticks = net_read_ticks;
        char avail[2];

        for (;;)
        {
            avail[0] = avail[1] = 0;
            int rc = transact(CMD_TCP_AVAILABLE, 0, 0, avail, 2, IO_TICKS);
            if (rc < 0)
                return rc;
            if (avail[0] || avail[1])
                break;

            char now = JIFFY;
            ticks -= (char)(now - start);
            start = now;
            if (ticks <= 0)
                return NET_ETIMEDOUT;
        }

        int n = transact(CMD_TCP_READ, 0, 0, rxbuf, WIC64_RXBUF, IO_TICKS);
        if (n < 0)
            return n;
        if (n > WIC64_RXBUF)
            return NET_EOVERFLOW;

        rxlen = n;
        rxpos = 0;
    }

    int n = rxlen - rxpos;
    if (n > len)
        n = len;
    memcpy(buf, rxbuf + rxpos, n);
    rxpos += n;
    return n;
}

static int wic64_close(void)
{
    rxlen = rxpos = 0;
    int rc = transact(CMD_TCP_CLOSE, 0, 0, rxbuf, 0, IO_TICKS);
    return rc < 0 ? rc : NET_OK;
}

const struct net_driver wic64_driver = {
    "WIC64",
    wic64_detect,
    wic64_connect,
    wic64_write,
    wic64_read,
    wic64_close,
};

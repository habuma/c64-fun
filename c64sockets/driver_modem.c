// Wi-Fi modem on the user port, driven with AT commands through the KERNAL's
// RS-232 support. Build with -dNET_MODEM.
//
// Dials with "ATDT host:port". Some modem firmware uses other syntax.
// Set the speed with -dNET_MODEM_BAUD=300, 1200 (default) or 2400.
#include <string.h>
#include <c64/kernalio.h>
#include "driver_modem.h"

#ifndef NET_MODEM_BAUD
#define NET_MODEM_BAUD 1200
#endif

#if NET_MODEM_BAUD == 300
#define RS_CONTROL 0x06
#elif NET_MODEM_BAUD == 2400
#define RS_CONTROL 0x0a
#else
#define RS_CONTROL 0x08     // 1200
#endif

#define RS_FILE   2
#define RS_DEVICE 2

#define JIFFY    (*(volatile char*)0x00a2)
#define RIBUF    (*(char* volatile*)0x00f7)    // KERNAL receive buffer pointer
#define ROBUF    (*(char* volatile*)0x00f9)    // KERNAL send buffer pointer
#define RIDBE    (*(volatile char*)0x029b)     // next free place in RIBUF
#define RIDBS    (*(volatile char*)0x029c)     // next byte to take from RIBUF

// The KERNAL fills and empties these from interrupts. Providing them stops it
// from taking memory at the top of BASIC.
static char inbuf[256];
static char outbuf[256];

static char settings[2] = { RS_CONTROL, 0 };
static char skip_lf;

// Not krnio_open: that closes the file again if the KERNAL returns carry set,
// which its RS-232 open does even when it worked.
static void kernal_open(void)
{
    __asm
    {
        lda #RS_FILE
        ldx #RS_DEVICE
        ldy #0
        jsr $ffba       // SETLFS
        jsr $ffc0       // OPEN
    }
}

static void rs_open(void)
{
    RIBUF = inbuf;
    ROBUF = outbuf;
    krnio_setnam_n(settings, 2);
    kernal_open();
}

static void rs_send(const char* p, int len)
{
    // BASIC's RUN and CLR forget open files, so reopen if needed
    if (!krnio_chkout(RS_FILE))
    {
        rs_open();
        krnio_chkout(RS_FILE);
    }
    for (int i = 0; i < len; i++)
        krnio_chrout(p[i]);
    krnio_clrchn();

    // The KERNAL only listens once the file has been selected for input
    krnio_chkin(RS_FILE);
    krnio_clrchn();
}

static void rs_text(const char* text)
{
    rs_send(text, strlen(text));
}

// Next received byte, or -1 if there is none
static int rs_poll(void)
{
    if (RIDBS == RIDBE)
        return -1;
    char i = RIDBS;
    char c = inbuf[i];
    RIDBS = i + 1;
    return c;
}

static int rs_get(int ticks)
{
    char last = JIFFY;
    for (;;)
    {
        int c = rs_poll();
        if (c >= 0)
            return c;
        char now = JIFFY;
        ticks -= (char)(now - last);
        last = now;
        if (ticks <= 0)
            return -1;
    }
}

static void pause(int ticks)
{
    char last = JIFFY;
    while (ticks > 0)
    {
        char now = JIFFY;
        ticks -= (char)(now - last);
        last = now;
    }
}

static void flush(void)
{
    while (rs_get(20) >= 0)
        ;
}

// Read one non-empty line from the modem. Returns 0 on timeout.
static int read_line(char* line, char size, int ticks)
{
    char n = 0;
    for (;;)
    {
        int c = rs_get(ticks);
        if (c < 0)
            return 0;
        if (c == 0x0d || c == 0x0a)
        {
            if (n)
            {
                skip_lf = (c == 0x0d);
                line[n] = 0;
                return 1;
            }
        }
        else if (n < size - 1)
            line[n++] = c;
    }
}

static int modem_answers(void)
{
    char line[24];

    flush();
    rs_text("ATE0\r");                  // also turns command echo off
    for (char i = 0; i < 3; i++)
    {
        if (!read_line(line, sizeof(line), 60))
            break;
        if (!strncmp(line, "OK", 2))
            return 1;
    }
    return 0;
}

// Leave data mode and end the call
static void hang_up(void)
{
    pause(70);                          // quiet time around +++
    rs_text("+++");
    pause(70);
    rs_text("ATH\r");
    flush();
}

static int modem_detect(void)
{
    rs_open();
    if (modem_answers())
        return 1;

    hang_up();                          // it may still be in a call
    if (modem_answers())
        return 1;

    krnio_close(RS_FILE);
    return 0;
}

static int modem_connect(const char* host, unsigned port)
{
    if (strlen(host) > 64)
        return NET_EINVAL;

    char digits[6];
    char i = sizeof(digits) - 1;
    digits[i] = 0;
    do {
        digits[--i] = '0' + port % 10;
        port /= 10;
    } while (port);

    flush();
    rs_text("ATDT ");
    rs_text(host);
    rs_text(":");
    rs_text(digits + i);
    rs_text("\r");

    char line[24];
    for (char tries = 0; tries < 6; tries++)
    {
        if (!read_line(line, sizeof(line), 1800))      // 30 seconds
            return NET_ETIMEDOUT;
        if (!strncmp(line, "CONNECT", 7))
            return NET_OK;
        if (!strncmp(line, "NO ", 3) || !strncmp(line, "ERROR", 5) ||
            !strncmp(line, "BUSY", 4))
            break;
    }
    return NET_ECONN;
}

static int modem_write(const char* buf, int len)
{
    rs_send(buf, len);
    return len;
}

static int modem_read(char* buf, int len)
{
    int c = rs_get(net_read_ticks);
    if (skip_lf)                        // rest of the "CONNECT" line ending
    {
        skip_lf = 0;
        if (c == 0x0a)
            c = rs_get(net_read_ticks);
    }
    if (c < 0)
        return NET_ETIMEDOUT;

    int n = 0;
    for (;;)
    {
        buf[n++] = c;
        if (n == len || (c = rs_poll()) < 0)
            return n;
    }
}

static int modem_close(void)
{
    hang_up();
    return NET_OK;
}

const struct net_driver modem_driver = {
    "MODEM",
    modem_detect,
    modem_connect,
    modem_write,
    modem_read,
    modem_close,
};

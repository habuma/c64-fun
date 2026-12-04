// Ultimate Command Interface (UCI) driver: the built-in networking of the
// C64 Ultimate, Ultimate 64 and Ultimate-II+.
//
// On firmware 3.15 and later the driver switches the interface on itself.
// Older firmware needs "Command Interface" enabled in the Ultimate menu.
//
// Written from the protocol as defined by the firmware project
// (https://github.com/GideonZ/1541ultimate): doc/uci_network_target,
// network_target.cc and command_protocol.vhd. NOT YET TESTED ON HARDWARE.
//
// Registers
//   $DF1C  read: status        write: control
//   $DF1D  read: ID ($C9)      write: command bytes
//   $DF1E  read: response data
//   $DF1F  read: status text
//
// The unlock: writing $AB to $D038 and then $CD to $D036 makes firmware 3.15+
// map the registers above even when Command Interface is off in the menu.
// Both writes, in that order, are needed. On other machines these addresses
// are unused VIC-II registers, so the writes do nothing.
#include <string.h>
#include "driver_uci.h"

// The host test defines these to run against a model of the hardware
#ifndef UCI_HOST_TEST
#define UCI_STATUS()       (*(volatile char*)0xdf1c)
#define UCI_CONTROL(v)     (*(volatile char*)0xdf1c = (v))
#define UCI_ID()           (*(volatile char*)0xdf1d)
#define UCI_COMMAND(v)     (*(volatile char*)0xdf1d = (v))
#define UCI_RESPONSE()     (*(volatile char*)0xdf1e)
#define UCI_STATUS_TEXT()  (*(volatile char*)0xdf1f)
#define UCI_JIFFY()        (*(volatile char*)0x00a2)   // 60Hz clock
#define UCI_UNLOCK()       ((*(volatile char*)0xd038 = 0xab), (*(volatile char*)0xd036 = 0xcd))
#endif

// Control bits
#define CTL_PUSH         0x01
#define CTL_ACCEPT       0x02
#define CTL_ABORT        0x04
#define CTL_CLEAR_ERROR  0x08

// Status bits
#define ST_CMD_BUSY      0x01
#define ST_ACCEPTING     0x02
#define ST_ABORTING      0x04
#define ST_ERROR         0x08
#define ST_STATE         0x30
#define ST_IDLE          0x00
#define ST_WORKING       0x10
#define ST_DATA_MORE     0x30
#define ST_HAS_DATA      0x20     // set in both data states
#define ST_STATUS_AVAIL  0x40
#define ST_DATA_AVAIL    0x80

#define TARGET_NETWORK     0x03
#define NET_IDENTIFY       0x01
#define NET_OPEN_TCP       0x07
#define NET_CLOSE_SOCKET   0x09
#define NET_READ_SOCKET    0x10
#define NET_WRITE_SOCKET   0x11

#define IO_TICKS     600      // 10 seconds
#define UNLOCK_TICKS 180      // 3 seconds for the registers to appear
#define MAX_READ     512      // stays within one 896 byte reply block
#define MAX_WRITE    512

static int  sock = -1;
static char command[80];
static char status_code[2];   // first two characters of the status text
static volatile char sink;    // every byte read from the Ultimate passes through here

// Call repeatedly while waiting. Returns nonzero once ticks have passed.
static char last_jiffy;
static int  ticks_left;

static void timer_start(int ticks)
{
    ticks_left = ticks;
    last_jiffy = UCI_JIFFY();
}

static int timer_expired(void)
{
    char now = UCI_JIFFY();
    ticks_left -= (char)(now - last_jiffy);
    last_jiffy = now;
    return ticks_left <= 0;
}

// Wait until (status & mask) == value
static int wait_status(char mask, char value)
{
    timer_start(IO_TICKS);
    while ((UCI_STATUS() & mask) != value)
        if (timer_expired())
            return 0;
    return 1;
}

// Wait until the Ultimate has finished working on the command
static int wait_reply(void)
{
    timer_start(IO_TICKS);
    for (;;)
    {
        char st = UCI_STATUS();
        if (!(st & (ST_CMD_BUSY | ST_ACCEPTING)) && (st & ST_STATE) != ST_WORKING)
            return 1;
        if (timer_expired())
            return 0;
    }
}

static int get_ready(void)
{
    if (!wait_status(ST_ABORTING, 0))
        return 0;

    // Release a reply left over from an earlier program or command
    timer_start(IO_TICKS);
    for (;;)
    {
        char st = UCI_STATUS();
        if ((st & ST_STATE) == ST_IDLE && !(st & ST_CMD_BUSY))
            return 1;
        if (st & ST_HAS_DATA)
            UCI_CONTROL(CTL_ACCEPT);
        if (timer_expired())
            return 0;
    }
}

// Send header followed by data, and collect the reply.
// The first skip response bytes go to head, the rest to response (up to size).
// Returns the number of bytes stored in response, or a NET_ error.
static int transact(const char* header, int header_len,
                    const char* data, int data_len,
                    char* head, char skip,
                    char* response, int size)
{
    char head_count = 0;
    int  stored = 0;
    char status_count = 0;

    status_code[0] = status_code[1] = 0;

    if (!get_ready())
        goto fail;

    for (int i = 0; i < header_len; i++)
        UCI_COMMAND(header[i]);
    for (int i = 0; i < data_len; i++)
        UCI_COMMAND(data[i]);
    UCI_CONTROL(CTL_PUSH);

    if (UCI_STATUS() & ST_ERROR)
    {
        UCI_CONTROL(CTL_CLEAR_ERROR);
        goto fail;
    }

    for (;;)                          // once per reply block
    {
        if (!wait_reply())
            goto fail;

        char more = (UCI_STATUS() & ST_STATE) == ST_DATA_MORE;

        // Every byte must be read, even ones that don't fit: reading is what
        // moves the Ultimate to the next byte. Each byte goes to the volatile
        // sink first, because Oscar64 1.32.273 dropped the read when the value
        // was only used in a branch, which left these loops spinning forever.
        while (UCI_STATUS() & ST_DATA_AVAIL)
        {
            sink = UCI_RESPONSE();
            if (head_count < skip)
                head[head_count++] = sink;
            else if (stored < size)
                response[stored++] = sink;
        }
        while (UCI_STATUS() & ST_STATUS_AVAIL)
        {
            sink = UCI_STATUS_TEXT();
            if (status_count < 2)
                status_code[status_count++] = sink;
        }

        UCI_CONTROL(CTL_ACCEPT);
        if (!wait_status(ST_ACCEPTING, 0))
            goto fail;
        if (!more)
            break;
    }

    if (head_count < skip)
        return NET_ECONN;
    return stored;

fail:
    UCI_CONTROL(CTL_ABORT);
    return NET_ETIMEDOUT;
}

// Status texts start with two ASCII digits, "00,OK" for success
static int status_is(char tens, char ones)
{
    return status_code[0] == tens && status_code[1] == ones;
}

// The ID register reads $C9 when the interface is there. Its top bit is
// clear while an interrupt is pending.
static int id_present(void)
{
    return (UCI_ID() & 0x7f) == 0x49;
}

static int uci_detect(void)
{
    sock = -1;

    // Unlock only when the interface isn't mapped already. Unlocking leaves an
    // abort pending in the Ultimate; transact() waits for that to clear before
    // sending the first command.
    if (!id_present())
    {
        UCI_UNLOCK();
        timer_start(UNLOCK_TICKS);
        while (!id_present())
            if (timer_expired())
                return 0;
    }

    command[0] = TARGET_NETWORK;
    command[1] = NET_IDENTIFY;
    int n = transact(command, 2, 0, 0, 0, 0, command + 2, sizeof(command) - 2);
    return n > 0 && status_is(0x30, 0x30);
}

static int uci_connect(const char* host, unsigned port)
{
    int n = strlen(host);
    if (n == 0 || n > (int)sizeof(command) - 5)
        return NET_EINVAL;

    command[0] = TARGET_NETWORK;
    command[1] = NET_OPEN_TCP;
    command[2] = port & 0xff;
    command[3] = port >> 8;
    memcpy(command + 4, host, n + 1);       // with the terminating zero

    char handle;
    int rc = transact(command, n + 5, 0, 0, 0, 0, &handle, 1);
    if (rc < 0)
        return rc;
    if (rc != 1 || !status_is(0x30, 0x30))
        return NET_ECONN;

    sock = (char)handle;
    return NET_OK;
}

static int uci_write(const char* buf, int len)
{
    if (sock < 0)
        return NET_ECONN;

    char header[3];
    header[0] = TARGET_NETWORK;
    header[1] = NET_WRITE_SOCKET;
    header[2] = sock;

    int done = 0;
    while (done < len)
    {
        int n = len - done;
        if (n > MAX_WRITE)
            n = MAX_WRITE;

        char count[2];
        int rc = transact(header, 3, buf + done, n, count, 2, 0, 0);
        if (rc < 0)
            return rc;

        int sent = (int)((unsigned)(char)count[0] | ((unsigned)(char)count[1] << 8));
        if (!status_is(0x30, 0x30) || sent <= 0 || sent > n)
            return NET_ECONN;
        done += sent;
    }
    return done;
}

static int uci_read(char* buf, int len)
{
    if (sock < 0)
        return NET_ECONN;
    if (len > MAX_READ)
        len = MAX_READ;

    char header[5];
    header[0] = TARGET_NETWORK;
    header[1] = NET_READ_SOCKET;
    header[2] = sock;
    header[3] = len & 0xff;
    header[4] = len >> 8;

    // The Ultimate waits only briefly for data, so poll until the timeout
    char start = UCI_JIFFY();
    int  ticks = net_read_ticks;

    for (;;)
    {
        char count[2];
        int stored = transact(header, 5, 0, 0, count, 2, buf, len);
        if (stored < 0)
            return stored;

        if (status_is(0x30, 0x30))          // 00: data
        {
            if (stored > 0)
                return stored;
        }
        else if (status_is(0x30, 0x31))     // 01: closed by the other side
        {
            sock = -1;                      // the Ultimate has closed it
            return NET_ECONN;
        }
        else if (!status_is(0x30, 0x32))    // 02: no data yet
            return NET_ECONN;

        char now = UCI_JIFFY();
        ticks -= (char)(now - start);
        start = now;
        if (ticks <= 0)
            return NET_ETIMEDOUT;
    }
}

static int uci_close(void)
{
    if (sock < 0)
        return NET_OK;

    command[0] = TARGET_NETWORK;
    command[1] = NET_CLOSE_SOCKET;
    command[2] = sock;
    sock = -1;

    int rc = transact(command, 3, 0, 0, 0, 0, 0, 0);
    return rc < 0 ? rc : NET_OK;
}

const struct net_driver uci_driver = {
    "UCI",
    uci_detect,
    uci_connect,
    uci_write,
    uci_read,
    uci_close,
};

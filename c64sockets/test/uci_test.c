// Runs driver_uci.c on your computer against a model of the Ultimate.
// The model follows the firmware sources, so this checks the driver's logic.
// It cannot show that the driver works on real hardware.
//
//   cc -funsigned-char -Wno-unknown-pragmas -o uci_test uci_test.c && ./uci_test
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned char model_status(void);
static void model_control(unsigned char v);
static unsigned char model_id(void);
static void model_command(unsigned char v);
static unsigned char model_response(void);
static unsigned char model_status_text(void);
static unsigned char model_jiffy(void);
static void model_unlock(void);

#define UCI_HOST_TEST
#define UCI_STATUS()       model_status()
#define UCI_CONTROL(v)     model_control(v)
#define UCI_ID()           model_id()
#define UCI_COMMAND(v)     model_command(v)
#define UCI_RESPONSE()     model_response()
#define UCI_STATUS_TEXT()  model_status_text()
#define UCI_JIFFY()        model_jiffy()
#define UCI_UNLOCK()       model_unlock()
#include "../driver_uci.c"

int net_read_ticks = 600;

// ---- model ----
static unsigned char id = 0xc9, jiffy;
static unsigned char cmd[900], resp[900];
static int  cmd_len, resp_len, resp_pos, stat_pos;
static char stat_text[64];
static int  state, busy;                 // state: 0 idle, 1 working, 2 last, 3 more
static int  hung, no_data_polls, peer_closed, two_blocks;
static char written[2000];
static int  written_len, commands;
static const char* incoming = "";

// Firmware 3.15+ unlock: with Command Interface off the registers are hidden
// until the unlock, then appear after a while with an abort still pending
static int  locked, unlock_works, unlocks, appear_reads, abort_reads;

static void answer(const void* data, int len, const char* status)
{
    memcpy(resp, data, len);
    resp_len = len;
    resp_pos = stat_pos = 0;
    strcpy(stat_text, status);
}

static void execute(void)
{
    static unsigned char out[900];
    assert(cmd[0] == 0x03);
    commands++;
    switch (cmd[1])
    {
    case 0x01: answer("ULTIMATE-II NETWORK INTERFACE V1.0", 34, "00,OK"); break;
    case 0x07:
        assert(cmd[cmd_len - 1] == 0);
        if (!strcmp((char*)cmd + 4, "nowhere"))
            answer("", 0, "84,UNRESOLVED HOST");
        else
        {
            assert((cmd[2] | cmd[3] << 8) == 8080);
            out[0] = 5;
            answer(out, 1, "00,OK");
        }
        break;
    case 0x11:
        assert(cmd[2] == 5);
        memcpy(written + written_len, cmd + 3, cmd_len - 3);
        written_len += cmd_len - 3;
        out[0] = (cmd_len - 3) & 0xff;
        out[1] = (cmd_len - 3) >> 8;
        answer(out, 2, "00,OK");
        break;
    case 0x10:
    {
        int want = cmd[3] | cmd[4] << 8;
        assert(cmd[2] == 5 && cmd_len == 5);
        if (no_data_polls)
        {
            no_data_polls--;
            answer("\xff\xff", 2, "02,NO DATA: 11");
            break;
        }
        int n = strlen(incoming);
        if (n > want) n = want;
        out[0] = n & 0xff;
        out[1] = n >> 8;
        memcpy(out + 2, incoming, n);
        incoming += n;
        answer(out, n + 2, (n == 0 && peer_closed) ? "01,CONNECTION CLOSED BY HOST" : "00,OK");
        break;
    }
    case 0x09: assert(cmd[2] == 5); answer("", 0, "00,OK"); break;
    default: assert(0);
    }
}

static unsigned char model_id(void)
{
    if (locked)
    {
        if (!unlocks || !unlock_works || appear_reads-- > 0)
            return 0xff;                 // nothing mapped here
        locked = 0;
        abort_reads = 5;
    }
    return id;
}

static void model_unlock(void) { unlocks++; }
static unsigned char model_jiffy(void) { return jiffy++; }
static void model_command(unsigned char v) { assert(state == 0); cmd[cmd_len++] = v; }

static void model_control(unsigned char v)
{
    if (v & 0x01)
    {
        assert(state == 0 && !locked && abort_reads == 0);
        state = 1;
        busy = 3;                        // stays busy for a few status reads
    }
    if (v & 0x02)
    {
        if (state == 3)                  // next block of a long reply
        {
            static unsigned char rest[900];
            int n = two_blocks;
            memcpy(rest, resp + resp_len, n);
            two_blocks = 0;
            answer(rest, n, "00,OK");
            state = 2;
        }
        else if (state == 2)
        {
            state = 0;
            cmd_len = 0;
        }
    }
    if (v & 0x04) { state = 0; cmd_len = 0; busy = 0; }
}

static unsigned char model_status(void)
{
    if (state == 1 && !hung && --busy <= 0)
    {
        execute();
        state = 2;
        if (two_blocks)                  // hold back the tail of the reply
        {
            resp_len -= two_blocks;
            stat_text[0] = 0;
            state = 3;
        }
    }
    assert(!locked);
    unsigned char st = state << 4;
    if (abort_reads > 0 && abort_reads--) st |= 0x04;
    if (state >= 2 && resp_pos < resp_len) st |= 0x80;
    if (state >= 2 && stat_text[stat_pos]) st |= 0x40;
    return st;
}

static unsigned char model_response(void) { return resp[resp_pos++]; }
static unsigned char model_status_text(void) { return stat_text[stat_pos++]; }

// ---- tests ----
int main(void)
{
    char buf[1000];

    locked = 1;                                  // no UCI at all
    assert(!uci_detect() && commands == 0 && unlocks == 1);
    unlock_works = 1; appear_reads = 50; unlocks = 0;
    assert(uci_detect() && unlocks == 1);        // switched on by the unlock
    assert(uci_detect() && unlocks == 1);        // already on: no second unlock
    id = 0xc9; assert(uci_detect());
    id = 0x49; assert(uci_detect());             // interrupt pending

    assert(uci_connect("nowhere", 8080) == NET_ECONN);
    assert(uci_connect("192.168.1.20", 8080) == NET_OK);

    char big[1300];
    for (int i = 0; i < 1300; i++) big[i] = 'a' + i % 26;
    assert(uci_write(big, 1300) == 1300);        // split into three commands
    assert(written_len == 1300 && !memcmp(written, big, 1300));

    incoming = "HELLO"; no_data_polls = 4;
    assert(uci_read(buf, sizeof(buf)) == 5 && !memcmp(buf, "HELLO", 5));

    incoming = "ABCDEFGH";
    assert(uci_read(buf, 3) == 3 && !memcmp(buf, "ABC", 3));
    assert(uci_read(buf, 100) == 5 && !memcmp(buf, "DEFGH", 5));

    incoming = "TWO BLOCK REPLY"; two_blocks = 6;
    assert(uci_read(buf, 100) == 15 && !memcmp(buf, "TWO BLOCK REPLY", 15));

    net_read_ticks = 30; no_data_polls = 100000;
    assert(uci_read(buf, 100) == NET_ETIMEDOUT);
    no_data_polls = 0;

    hung = 1;
    assert(uci_read(buf, 100) == NET_ETIMEDOUT && state == 0);   // aborted
    hung = 0;

    peer_closed = 1; incoming = "";
    assert(uci_read(buf, 100) == NET_ECONN);
    int before = commands;
    assert(uci_close() == NET_OK && commands == before);  // already closed

    assert(uci_connect("192.168.1.20", 8080) == NET_OK);
    state = 2;                                   // stale reply left behind
    assert(uci_close() == NET_OK);

    printf("all UCI driver tests passed\n");
    return 0;
}

//
// BASIC wedge adding the ASK command
//
//   ASK TELL ME A JOKE                send the rest of the line
//   ASK "TELL ME A JOKE":PRINT        quoted, so more statements can follow
//   ASK SETSERVER 192.168.1.20:8080   set the proxy server (port defaults to 8080)
//   ASK SETSERVER                     show the proxy server
//   ASK CLEAR                         start a new conversation
//
// Based on basic-wedge. The question goes by HTTP POST to /ask on the proxy
// (proxy/ask_proxy.py or your own server); CLEAR is a POST to /clear.
//

#include <stdio.h>
#include <string.h>
#include "../../c64sockets/c64http.h"

// Everything (code, data, heap and C stack) must fit below this address.
// More network drivers need more room, leaving less memory for BASIC. The
// drivers are chosen with -dNET_... switches; see c64sockets/README.md.
// Unoptimized debug builds (VS Code's debug build defines DEBUG) are bigger
// and get extra room.
#ifdef DEBUG
#define DEBUG_ROOM 0x0400
#else
#define DEBUG_ROOM 0
#endif

#if defined(NET_ETHERNET) && (defined(NET_UCI) || defined(NET_WIC64) || defined(NET_MODEM))
#define BASIC_START (0x7800 + DEBUG_ROOM)
#elif defined(NET_ETHERNET)
#define BASIC_START (0x6000 + DEBUG_ROOM)
#elif (defined(NET_UCI) && defined(NET_WIC64) && defined(NET_MODEM))
#define BASIC_START (0x5800 + DEBUG_ROOM)
#elif (defined(NET_UCI) && (defined(NET_WIC64) || defined(NET_MODEM))) || (defined(NET_WIC64) && defined(NET_MODEM))
#define BASIC_START (0x5000 + DEBUG_ROOM)
#else
#define BASIC_START (0x4800 + DEBUG_ROOM)
#endif

#pragma stacksize(0x0400)
#pragma heapsize(0x0100)
#pragma region(main, 0x0880, BASIC_START, , , {code, data, bss, heap, stack})

#define DEFAULT_PORT    8080
#define ANSWER_SECONDS  120

// BASIC "execute next statement" vector
#define IGONE (*(void* volatile*) 0x0308)

__export void* old_igone = (void*) 0xa7e4;
__export unsigned c_stack;
__export char saved_txtptr[2];
__export char basic_zeropage[0x8e];

// Where the command's arguments start, and the last byte the command used
__export const char* arg_ptr;
__export const char* resume_ptr;

static char server_host[48] = "127.0.0.1";
static unsigned server_port = DEFAULT_PORT;
static char have_network;

static char line[96];           // the argument as PETSCII text
static char question[96];       // the argument as ASCII
static char url[72];
static char answer[800];

//
// Reading the argument
//

static void append(char* len, char c)
{
    if (*len < sizeof(line) - 1)
        line[(*len)++] = c;
}

// BASIC has already replaced keywords in the line with one-byte tokens.
// Expand them again using the keyword table in the BASIC ROM.
static void append_keyword(char* len, char token)
{
    const volatile char* table = (const volatile char*) 0xa09e;

    for (char skip = token - 0x80; skip > 0; skip--)
    {
        while (!(*table & 0x80))
            table++;
        table++;
    }
    for (;;)
    {
        char c = *table++;
        append(len, c & 0x7f);
        if (c & 0x80)
            break;
    }
}

// Copy the argument into line[]. Returns nonzero if it was too long.
static char read_argument(void)
{
    const char* p = arg_ptr;
    char len = 0;
    char quoted = 0;

    while (*p == ' ')
        p++;

    if (*p == '"')
    {
        p++;
        quoted = 1;
        while (*p && *p != '"')
            append(&len, *p++);
        resume_ptr = *p ? p : p - 1;
    }
    else
    {
        char in_quotes = 0;
        while (*p)
        {
            char c = *p++;
            if (c == '"')
                in_quotes = !in_quotes;

            if (c < 0x80 || in_quotes)
                append(&len, c);
            else if (c == 0x99)                 // '?' is stored as PRINT
                append(&len, '?');
            else if (c <= 0xcb)
                append_keyword(&len, c);
        }
        resume_ptr = p - 1;
    }

    line[len] = 0;
    return len == sizeof(line) - 1;
}

static void to_ascii(void)
{
    char n = 0;
    for (char i = 0; line[i]; i++)
    {
        char c = line[i];
        if (c >= 0x41 && c <= 0x5a)             // unshifted letters
            question[n++] = c + 0x20;
        else if (c >= 0xc1 && c <= 0xda)        // shifted letters
            question[n++] = c - 0x80;
        else if (c >= 0x20 && c <= 0x5d)
            question[n++] = c;
    }
    question[n] = 0;
}

//
// ASK SETSERVER host[:port]
//

static void show_server(void)
{
    printf("SERVER ");
    http_print(server_host);
    printf(":%u\n", server_port);
}

static void set_server(const char* text)
{
    char host[48];
    char n = 0;
    unsigned long port = DEFAULT_PORT;

    while (*text == ' ')
        text++;
    if (!*text)
    {
        show_server();
        return;
    }

    while (*text && *text != ':' && *text != ' ' && *text != '/' && n < sizeof(host) - 1)
        host[n++] = *text++;
    host[n] = 0;

    if (*text == ':')
    {
        text++;
        port = 0;
        while (*text >= '0' && *text <= '9' && port < 100000)
            port = port * 10 + (*text++ - '0');
    }
    while (*text == ' ')
        text++;

    if (!n || *text || port == 0 || port > 65535)
    {
        printf("USE: ASK SETSERVER HOST:PORT\n");
        return;
    }

    strcpy(server_host, host);
    server_port = port;
    show_server();
}

//
// The command
//

// POST body to an endpoint of the server, such as "ask". Returns the HTTP
// status, or 0 after printing why there was no reply.
static int post(const char* endpoint, const char* body, struct http_response* resp)
{
    if (!have_network)
        have_network = net_init() == NET_OK;
    if (!have_network)
    {
        printf("NO NETWORK DEVICE\n");
        return 0;
    }

    sprintf(url, "http://%s:%u/%s", server_host, server_port, endpoint);

    int rc = http_post(url, "text/plain", body, resp);
    if (rc != NET_OK)
    {
        if (rc == NET_ECONN)
            printf("CANNOT REACH SERVER\n");
        else if (rc == NET_ETIMEDOUT)
            printf("NO ANSWER (TIMEOUT)\n");
        else
            printf("NETWORK ERROR %d\n", rc);
        return 0;
    }
    return resp->status;
}

static void send_question(void)
{
    struct http_response resp = { answer, sizeof(answer) };
    int status = post("ask", question, &resp);
    if (!status)
        return;

    if (status != 200)
        printf("SERVER ERROR %d\n", status);
    http_print(resp.body);
    printf("\n");
    if (resp.truncated)
        printf("(CUT SHORT)\n");
}

//
// ASK CLEAR
//

// Is the argument just CLEAR? It may be followed by ':' and more statements,
// so it is checked in the BASIC line itself. CLEAR contains no BASIC keyword,
// so it is stored as plain letters.
static char is_clear(void)
{
    const char* p = arg_ptr;
    while (*p == ' ')
        p++;
    for (char i = 0; i < 5; i++)
        if (*p++ != "CLEAR"[i])
            return 0;
    while (*p == ' ')
        p++;
    if (*p && *p != ':')
        return 0;

    resume_ptr = p - 1;
    return 1;
}

// Ask the server to start a new conversation. Questions after this don't
// build on earlier ones. The server may still keep the old conversation.
static void new_conversation(void)
{
    struct http_response resp = { answer, sizeof(answer) };
    int status = post("clear", "", &resp);
    if (!status)
        return;

    if (status >= 200 && status < 300)
        printf("STARTING NEW CONVERSATION\n");
    else
    {
        printf("SERVER ERROR %d\n", status);
        http_print(resp.body);
        printf("\n");
    }
}

void ask_command(void)
{
    if (is_clear())
    {
        new_conversation();
        return;
    }

    char too_long = read_argument();
    to_ascii();

    // "SETSERVER" alone or followed by an address; other text is a question
    if (!strncmp(question, "setserver", 9) && (!question[9] || question[9] == ' '))
    {
        set_server(question + 9);
    }
    else if (too_long)
        printf("QUESTION TOO LONG\n");
    else if (!question[0])
        printf("USE: ASK YOUR QUESTION\n");
    else
        send_question();
}

//
// Wedge plumbing
//

__asm wedge {
    lda $7a             // remember TXTPTR
    sta saved_txtptr
    lda $7b
    sta saved_txtptr + 1

    jsr $0073           // CHRGET: first character of the statement
    cmp #$41            // 'A'
    bne pass

    ldy #1              // ASK has no BASIC keywords in it, so it is
    lda ($7a), y        // not tokenized and can be compared as plain text
    cmp #$53            // 'S'
    bne pass
    iny
    lda ($7a), y
    cmp #$4b            // 'K'
    bne pass

    clc                 // arguments start after the 'K'
    lda $7a
    adc #3
    sta arg_ptr
    lda $7b
    adc #0
    sta arg_ptr + 1

    ldx #0
saveloop:
    lda $02, x
    sta basic_zeropage, x
    inx
    cpx #$8e
    bne saveloop

    lda c_stack         // $23/$24 is Oscar64's stack pointer
    sta $23
    lda c_stack + 1
    sta $24

    jsr ask_command

    ldx #0
restore:
    lda basic_zeropage, x
    sta $02, x
    inx
    cpx #$8e
    bne restore

    lda resume_ptr      // continue after what the command used
    sta $7a
    lda resume_ptr + 1
    sta $7b
    jsr $0073
    jmp $a7ae           // BASIC main loop

pass:
    lda saved_txtptr    // not ASK: restore TXTPTR and let BASIC handle it
    sta $7a
    lda saved_txtptr + 1
    sta $7b
    jmp (old_igone)
}

int main() {
    void* handler = (void*) wedge;

    have_network = net_init() == NET_OK;
    net_set_timeout(ANSWER_SECONDS);

    // Installing twice would chain the wedge to itself and hang BASIC
    if (IGONE != handler) {
        c_stack = *(volatile unsigned*) 0x23;

        // Create an empty BASIC program at the new start of BASIC memory
        volatile char* basic = (volatile char*) BASIC_START;
        basic[0] = 0;
        basic[1] = 0;
        basic[2] = 0;
        *(volatile unsigned*) 0x2b = BASIC_START + 1;

        old_igone = IGONE;
        IGONE = handler;
    }

    if (!have_network)
        printf("WARNING: NO NETWORK DEVICE\n");
    printf("ASK COMMAND INSTALLED.\n");
    show_server();

    // The C code above used zero page that belongs to BASIC. Put BASIC's
    // variable and string pointers back. This must come after all other work.
    *(volatile char*) 0x18 = 0;                     // lets temp strings be freed
    *(volatile unsigned*) 0x2d = BASIC_START + 3;   // start of variables
    *(volatile unsigned*) 0x2f = BASIC_START + 3;   // start of arrays
    *(volatile unsigned*) 0x31 = BASIC_START + 3;   // end of arrays
    *(volatile unsigned*) 0x33 = 0xa000;            // bottom of strings
    *(volatile unsigned*) 0x37 = 0xa000;            // top of BASIC memory

    return 0;
}

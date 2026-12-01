//
// BASIC wedge adding the ASK command:
//
//     ASK "WHY IS THE SKY BLUE?"
//
// It sends the question in an HTTP POST from a Commodore 64 Ultimate, using
// the HTTP target of the Ultimate Command Interface (UCI), and prints the
// answer. The firmware does the HTTP and JSON work. Needs firmware 3.15 or
// later.
//
// The whole program stays where it was loaded. To protect it, the installer
// moves the start of BASIC memory up to BASIC_START.
//

#include <stdio.h>
#include <string.h>
#include <conio.h>
#include "ultimate_common_lib.h"
#include "ultimate_http_lib.h"

#define ASK_URL "http://192.168.4.197:8080/ask"

// Everything (code, data, heap and C stack) must fit below this address.
// If the program outgrows it, the build fails; raise it (here only).
#define BASIC_START 0x4000

#pragma stacksize(0x0400)
#pragma heapsize(0x0100)
#pragma region(main, 0x0880, BASIC_START, , , {code, data, bss, heap, stack})

// The longest key or value that one body command can carry.
#define MAX_STRING 255

// The longest URL that fits the library's command buffer.
#define MAX_URL (UII_COMMAND_MAX - 3)

// UCI state bits of the status register
#define UCI_STATE_MASK 0x30
#define UCI_STATE_BUSY 0x10

// One property of a JSON object. Only string values are supported.
struct JsonField {
    const char *name;
    const char *value;
};

// A request body: a flat JSON object.
struct JsonBody {
    const struct JsonField *fields;
    unsigned char count;
};

// The firmware copies strings into the JSON without escaping them, so
// characters that would need escaping can't be sent.
static bool is_safe_string(const char *text)
{
    if (strlen(text) > MAX_STRING)
        return false;

    for (; *text; text++) {
        if (*text == '"' || *text == '\\' || (unsigned char)*text < 0x20)
            return false;
    }
    return true;
}

// Only http:// is accepted. The firmware takes https:// URLs too, but it
// connects to port 443 without TLS, so they don't work.
static bool is_supported_url(const char *url)
{
    unsigned length = strlen(url);
    return length > 7 && length <= MAX_URL && strncmp(url, "http://", 7) == 0;
}

// Creates a body handle holding the fields. Returns UII_HTTP_NO_BODY on
// failure, with the reason printed.
static char create_body(const struct JsonBody *body)
{
    char handle = uii_http_body_create(HTTP_TYPE_JSON_OBJ);
    if (handle == UII_HTTP_NO_HANDLE) {
        printf("Body failed: %s\n", uii_status);
        return UII_HTTP_NO_BODY;
    }

    for (unsigned char i = 0; i < body->count; i++) {
        uii_http_body_add_string(handle, body->fields[i].name, body->fields[i].value);
        if (!UII_HTTP_OK) {
            printf("Body failed: %s\n", uii_status);
            uii_http_body_free(handle);
            return UII_HTTP_NO_BODY;
        }
    }
    return handle;
}

// A query reply can arrive in several packets. Reads its next byte,
// moving on to the next packet when needed.
static bool reply_byte(char *out)
{
    while (!uii_isdataavailable()) {
        if (!uii_ismoredataavailable())
            return false;

        uii_readstatus();
        uii_accept();
        while ((uii_reg_read.status & UCI_STATE_MASK) == UCI_STATE_BUSY)
            ;
    }
    return uii_readdata_to(out, 1) == 1;
}

// Discards the rest of a query reply, so the next command can be sent.
static void reply_finish(void)
{
    char c;
    while (reply_byte(&c))
        ;
    uii_readstatus();
    uii_accept();
}

// Prints a character of UTF-8 text. Other bytes could act as C64 control
// codes (one clears the screen), so anything that isn't plain ASCII shows
// as a single '?'.
static void print_text_char(char c)
{
    unsigned char u = (unsigned char)c;

    if (u == '\n' || (u >= 0x20 && u < 0x7f))
        putchar(c);
    else if (u >= 0xc0)         // first byte of a non-ASCII character
        putchar('?');
}

// Prints one string property of a response body, without quotes.
// Returns false if it's missing, isn't a string or can't be read.
static bool print_property(char handle, const char *name)
{
    char type, length, c;

    uii_http_body_query(handle, name);

    // A string reply is a type byte, a length byte and the characters.
    // One byte can't hold a length over 255, but the firmware still sends
    // all the text, so read to the end of the reply instead.
    bool ok = reply_byte(&type) && type == HTTP_DATA_STRING && reply_byte(&length);
    if (ok) {
        while (reply_byte(&c))
            print_text_char(c);
    }

    reply_finish();
    return ok;
}

// Sends the request, then prints the answer, or what went wrong.
static bool exchange(char request, char body)
{
    char response_header, response_body;

    if (!uii_http_exchange(request, body, &response_header, &response_body)) {
        printf("Request failed: %s\n", uii_status);
        return false;
    }

    // Reading the answer overwrites the status, so get the code first.
    int code = uii_http_status_code();

    bool ok = print_property(response_body, "answer");
    if (ok)
        putchar('\n');
    else {
        printf("\nCouldn't read \"answer\".\n");
        if (code > 0)
            printf("HTTP status: %d\n", code);
    }

    uii_http_body_free(response_body);
    uii_http_header_free(response_header);
    return ok;
}

// Sends body as a JSON POST to an http:// URL and prints the
// "answer" property of the response.
// The URL and the strings in body must be ASCII.
// Returns true if "answer" was read from the response, whatever its HTTP status.
static bool post(const char *url, const struct JsonBody *body)
{
    if (!is_supported_url(url)) {
        printf("Unsupported URL.\n");
        return false;
    }

    for (unsigned char i = 0; i < body->count; i++) {
        if (!is_safe_string(body->fields[i].name) || !is_safe_string(body->fields[i].value)) {
            printf("Unsupported text in field %u.\n", i);
            return false;
        }
    }

    if (!uii_wait_for_uci(5)) {
        printf("Ultimate Command Interface not found.\n"
               "Enable it in the Ultimate menu.\n");
        return false;
    }

    uii_http_identify();
    if (!UII_HTTP_OK) {
        printf("No HTTP support. Firmware 3.15 or\nlater is needed. %s\n", uii_status);
        return false;
    }

    // The firmware adds Host, Content-Type and Content-Length itself.
    char request = uii_http_header_create(HTTP_VERB_POST, url);
    if (request == UII_HTTP_NO_HANDLE) {
        printf("Request failed: %s\n", uii_status);
        return false;
    }

    bool ok = false;
    char request_body = create_body(body);
    if (request_body != UII_HTTP_NO_BODY) {
        ok = exchange(request, request_body);
        uii_http_body_free(request_body);
    }

    uii_http_header_free(request);
    return ok;
}

//
// The command
//

// The longest question, plus its terminator
static char question[MAX_STRING + 1];

// Set when ASK isn't followed by a string, for the wedge to report
__export char syntax_error;

// C and BASIC both use zero page $02-$8F, so BASIC's copy is saved here while
// C code runs.
__export char basic_zeropage[0x8e];

// BASIC's text pointer ($7A/$7B), within the saved copy
#define BASIC_TXTPTR (*(const char **)&basic_zeropage[0x7a - 0x02])

// Converts a typed PETSCII character to ASCII. Unshifted letters become
// lowercase and shifted letters uppercase. Returns 0 if there's no match.
static char petscii_to_ascii(unsigned char c)
{
    if (c >= 0x41 && c <= 0x5a)
        return c + 0x20;
    if (c >= 0xc1 && c <= 0xda)
        return c - 0x80;
    if ((c >= 0x20 && c <= 0x40) || c == 0x5b || c == 0x5d)
        return c;
    return 0;
}

// Reads the quoted string after ASK into question, leaving BASIC's text
// pointer on the last character read. As in BASIC, the closing quote is
// optional at the end of a line.
static bool read_question(bool *supported)
{
    const char *p = BASIC_TXTPTR + 1;
    unsigned length = 0;

    while (*p == ' ')
        p++;
    if (*p != '"')
        return false;
    p++;

    *supported = true;
    while (*p && *p != '"') {
        char c = petscii_to_ascii((unsigned char)*p++);
        if (c && length < MAX_STRING)
            question[length++] = c;
        else
            *supported = false;
    }
    question[length] = 0;

    BASIC_TXTPTR = *p ? p : p - 1;
    return true;
}

__export void ask_command(void)
{
    bool supported = false;

    syntax_error = !read_question(&supported);
    if (syntax_error)
        return;

    if (!supported) {
        printf("?UNSUPPORTED CHARACTER OR TOO LONG\n");
        return;
    }

    // Answers are mixed case, so switch to the lowercase character set,
    // and translate ASCII to PETSCII on output.
    *(volatile char *)0xd018 |= 0x02;
    iocharmap(IOCHM_PETSCII_2);

    static const struct JsonField fields[] = {
        {"question", question}
    };
    static const struct JsonBody body = {fields, 1};

    post(ASK_URL, &body);

    // Back to no translation, for the next command's error messages
    iocharmap(IOCHM_ASCII);
}

//
// Wedge plumbing
//

// BASIC "execute next statement" vector
#define IGONE (*(void* volatile*) 0x0308)

// Original vector, for statements that aren't ours. Defaults to BASIC's own.
__export void* old_igone = (void*) 0xa7e4;

// C stack pointer, captured by the installer
__export unsigned c_stack;

__export char saved_txtptr[2];

// BASIC enters here before each statement. This must be assembly: it's reached
// by a jump rather than a call, and it can't use C until zero page is saved.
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

    clc                 // move TXTPTR to the 'K'
    lda $7a
    adc #2
    sta $7a
    bcc save
    inc $7b

save:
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

    lda syntax_error
    bne error

    jsr $0073           // step past the command
    jmp $a7ae           // BASIC main loop (errors if junk follows)

error:
    jmp $af08           // ?SYNTAX ERROR

pass:
    lda saved_txtptr    // not ASK: restore TXTPTR and let BASIC handle it
    sta $7a
    lda saved_txtptr + 1
    sta $7b
    jmp (old_igone)
}

int main(void)
{
    void* handler = (void*) wedge;

    // Installing twice would chain the wedge to itself and hang BASIC
    if (IGONE != handler) {
        c_stack = *(volatile unsigned*) 0x23;

        // Create an empty BASIC program at the new start of BASIC memory
        volatile char* basic = (volatile char*) BASIC_START;
        basic[0] = 0;
        basic[1] = 0;
        basic[2] = 0;
        *(volatile unsigned*) 0x2b = BASIC_START + 1;   // start of program
        *(volatile unsigned*) 0x2d = BASIC_START + 3;   // start of variables
        *(volatile unsigned*) 0x2f = BASIC_START + 3;   // start of arrays
        *(volatile unsigned*) 0x31 = BASIC_START + 3;   // end of arrays

        old_igone = IGONE;
        IGONE = handler;
    }

    printf("ASK COMMAND INSTALLED.\n");

    return 0;
}

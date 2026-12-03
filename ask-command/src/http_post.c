#include <stdio.h>
#include "http_post.h"

// UCI state bits of the status register
#define UCI_STATE_MASK 0x30
#define UCI_STATE_BUSY 0x10

// Output uses puts and putchar rather than printf, which would add about
// 2.4K of formatting code. Oscar64's puts doesn't add a newline.

// Prints message, then the firmware's last status text.
static void print_status(const char *message)
{
    puts(message);
    puts(uii_status);
    putchar('\n');
}

// Prints a non-negative number in decimal.
static void print_number(unsigned n)
{
    if (n >= 10)
        print_number(n / 10);
    putchar('0' + n % 10);
}

// Creates a body handle holding the fields. Returns UII_HTTP_NO_BODY on
// failure, with the reason printed.
static char create_body(const struct JsonBody *body)
{
    char handle = uii_http_body_create(HTTP_TYPE_JSON_OBJ);
    if (handle == UII_HTTP_NO_HANDLE) {
        print_status("Body failed: ");
        return UII_HTTP_NO_BODY;
    }

    for (unsigned char i = 0; i < body->count; i++) {
        uii_http_body_add_string(handle, body->fields[i].name, body->fields[i].value);
        if (!UII_HTTP_OK) {
            print_status("Body failed: ");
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
static void exchange(char request, char body)
{
    char response_header, response_body;

    if (!uii_http_exchange(request, body, &response_header, &response_body)) {
        print_status("Request failed: ");
        return;
    }

    // Reading the answer overwrites the status, so get the code first.
    int code = uii_http_status_code();

    if (print_property(response_body, "answer"))
        putchar('\n');
    else {
        puts("\nCouldn't read \"answer\".\n");
        if (code > 0) {
            puts("HTTP status: ");
            print_number(code);
            putchar('\n');
        }
    }

    uii_http_body_free(response_body);
    uii_http_header_free(response_header);
}

void post(const char *url, const struct JsonBody *body)
{
    if (!uii_wait_for_uci(5)) {
        puts("Ultimate Command Interface not found.\n"
             "Enable it in the Ultimate menu.\n");
        return;
    }

    uii_http_identify();
    if (!UII_HTTP_OK) {
        print_status("No HTTP support. Firmware 3.15 or\nlater is needed. ");
        return;
    }

    // The firmware adds Host, Content-Type and Content-Length itself.
    char request = uii_http_header_create(HTTP_VERB_POST, url);
    if (request == UII_HTTP_NO_HANDLE) {
        print_status("Request failed: ");
        return;
    }

    char request_body = create_body(body);
    if (request_body != UII_HTTP_NO_BODY) {
        exchange(request, request_body);
        uii_http_body_free(request_body);
    }

    uii_http_header_free(request);
}

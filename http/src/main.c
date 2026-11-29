//
// Sends an HTTP POST with a small JSON body from a Commodore 64 Ultimate,
// using the Ultimate Command Interface (UCI) TCP sockets.
//

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <conio.h>
#include "ultimate_common_lib.h"
#include "ultimate_network_lib.h"

// Give up if the server sends nothing for this long.
#define TIMEOUT_SECONDS 15

// The two length bytes of a read reply share uii_data with the payload.
#define READ_SIZE (DATA_QUEUE_SZ - 4)

// Size limits, including the terminating zero. The library can't send much
// more than 512 bytes in one write, so the headers and the body are each
// built in a buffer of that size and sent separately.
#define HOST_SIZE 64
#define MESSAGE_SIZE 512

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

struct Url {
    char host[HOST_SIZE];
    unsigned port;
    const char *path; // points into the original URL string
};

static struct Url target;
static char headers[MESSAGE_SIZE];
static char json[MESSAGE_SIZE];
static unsigned json_length;
static bool json_overflow;

// Splits "http://host[:port][/path]". Returns false if it can't be used.
static bool parse_url(const char *url, struct Url *out)
{
    if (strncmp(url, "http://", 7) != 0)
        return false;
    url += 7;

    unsigned length = 0;
    while (*url && *url != ':' && *url != '/') {
        if (length == HOST_SIZE - 1)
            return false;
        out->host[length++] = *url++;
    }
    out->host[length] = 0;
    if (length == 0)
        return false;

    out->port = 80;
    if (*url == ':') {
        url++;
        unsigned long port = 0;
        while (*url >= '0' && *url <= '9') {
            port = port * 10 + (*url++ - '0');
            if (port > 65535)
                return false;
        }
        if (port == 0 || (*url && *url != '/'))
            return false;
        out->port = (unsigned)port;
    }

    out->path = *url ? url : "/";
    return true;
}

static void json_put(char c)
{
    if (json_length < MESSAGE_SIZE - 1)
        json[json_length++] = c;
    else
        json_overflow = true;
}

// Writes a quoted JSON string, escaping where JSON requires it.
static void json_put_string(const char *text)
{
    static const char hex[] = "0123456789abcdef";

    json_put('"');
    for (; *text; text++) {
        char c = *text;
        if (c == '"' || c == '\\') {
            json_put('\\');
            json_put(c);
        } else if ((unsigned char)c < 0x20) {
            json_put('\\');
            json_put('u');
            json_put('0');
            json_put('0');
            json_put(hex[(c >> 4) & 15]);
            json_put(hex[c & 15]);
        } else {
            json_put(c);
        }
    }
    json_put('"');
}

// Serializes body into json. Returns false if it doesn't fit.
static bool build_json(const struct JsonBody *body)
{
    json_length = 0;
    json_overflow = false;

    json_put('{');
    for (unsigned char i = 0; i < body->count; i++) {
        if (i > 0)
            json_put(',');
        json_put_string(body->fields[i].name);
        json_put(':');
        json_put_string(body->fields[i].value);
    }
    json_put('}');

    json[json_length] = 0;
    return !json_overflow;
}

// HTTP/1.0 keeps the server from using a chunked response, and makes it
// close the connection when the response is complete.
// Returns false if the headers don't fit.
static bool build_headers(const struct Url *url)
{
    // 128 covers the fixed text, the port number and the content length.
    if (strlen(url->path) + strlen(url->host) + 128 > MESSAGE_SIZE)
        return false;

    char port[8] = "";
    if (url->port != 80)
        sprintf(port, ":%u", url->port);

    sprintf(headers,
        "POST %s HTTP/1.0\r\n"
        "Host: %s%s\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: %u\r\n"
        "Connection: close\r\n"
        "\r\n",
        url->path, url->host, port, json_length);
    return true;
}

// Prints the status line and the body, skipping the other headers.
// The response can arrive in several pieces, split at any byte.
static bool print_response(char socket)
{
    bool in_status = true, in_body = false, received = false;
    unsigned line_length = 0;
    clock_t last_data = clock();

    for (;;) {
        unsigned count = uii_socketread(socket, READ_SIZE);

        if (count == 0) // server closed the connection
            return received;

        if (count == 0xffff) { // nothing has arrived yet
            if (clock() - last_data > (clock_t)TIMEOUT_SECONDS * CLOCKS_PER_SEC) {
                printf("\nTimed out. %s\n", uii_status);
                return false;
            }
            continue;
        }

        if (count > READ_SIZE) {
            printf("\nBad read. %s\n", uii_status);
            return false;
        }

        received = true;
        last_data = clock();

        for (unsigned i = 0; i < count; i++) {
            char c = uii_data[i + 2];

            if (in_body) {
                putchar(c);
            } else if (c == '\n') {
                if (in_status) {
                    in_status = false;
                    printf("\n\n");
                } else if (line_length == 0) {
                    in_body = true; // blank line ends the headers
                }
                line_length = 0;
            } else if (c != '\r') {
                if (in_status)
                    putchar(c);
                line_length++;
            }
        }
    }
}

// Sends body as a JSON POST to an http:// URL and prints the response.
// The URL and the strings in body must be ASCII.
// Returns true if a response was received, whatever its HTTP status.
static bool post(const char *url, const struct JsonBody *body)
{
    if (!parse_url(url, &target)) {
        printf("Unsupported URL.\n");
        return false;
    }

    if (!build_json(body) || !build_headers(&target)) {
        printf("Request too large.\n");
        return false;
    }

    if (!uii_wait_for_uci(5)) {
        printf("Ultimate Command Interface not found.\n"
               "Enable it in the Ultimate menu.\n");
        return false;
    }

    printf("Connecting to %s...\n", target.host);

    char socket = uii_tcpconnect(target.host, target.port);
    if (!UII_SUCCESS) {
        printf("Connect failed: %s\n", uii_status);
        return false;
    }

    printf("Sending POST %s\n%s\n\n", target.path, json);

    // The strings are already ASCII, so send them without conversion.
    uii_socketwrite(socket, headers);
    if (UII_SUCCESS)
        uii_socketwrite(socket, json);
    if (!UII_SUCCESS) {
        printf("Send failed: %s\n", uii_status);
        uii_socketclose(socket);
        return false;
    }

    bool ok = print_response(socket);
    if (!ok)
        printf("\nNo complete response.\n");

    // The firmware has already closed the socket if the server hung up;
    // closing it again then only returns an error status.
    uii_socketclose(socket);
    return ok;
}

int main(void)
{
    // Lowercase character set, and translate ASCII to PETSCII on output.
    iocharmap(IOCHM_PETSCII_2);
    clrscr();

    static const struct JsonField fields[] = {
        {"name", "habuma"}
    };
    static const struct JsonBody body = {fields, 1};

    if (post("http://api.restful-api.dev/objects", &body))
        printf("\n\nDone.\n");

    return 0;
}

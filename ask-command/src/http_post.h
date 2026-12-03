//
// JSON POST over the Commodore 64 Ultimate's HTTP client, using the HTTP
// target of the Ultimate Command Interface (UCI). The firmware does the
// HTTP and JSON work. Needs C64U firmware with HTTP support.
//

#ifndef HTTP_POST_H
#define HTTP_POST_H

#include "ultimate_common_lib.h"
#include "ultimate_http_lib.h"

// The longest key or value that one body command can carry.
#define MAX_STRING 255

// The longest URL that fits the library's command buffer.
#define MAX_URL (UII_COMMAND_MAX - 3)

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

// Sends body as a JSON POST to an http:// URL and prints the "answer"
// property of the response, or what went wrong.
//
// The URL must be at most MAX_URL characters. Only http:// works: the
// firmware takes https:// URLs too, but it connects to port 443 without TLS.
//
// The strings in body must be ASCII, at most MAX_STRING characters, and free
// of '"', '\' and control characters: the firmware copies strings into the
// JSON without escaping them.
void post(const char *url, const struct JsonBody *body);

#pragma compile("http_post.c")

#endif

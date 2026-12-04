// c64http: minimal HTTP GET and POST on top of c64sockets.
// Call net_init() once before using it. Plain http:// only.
#ifndef C64HTTP_H
#define C64HTTP_H

#include "c64sockets.h"

// Added to the NET_ codes
#define HTTP_EURL    -6   // URL not understood, or request headers too long
#define HTTP_EPROTO  -7   // reply was not a usable HTTP response

struct http_response
{
    // Set these before the call
    char* body;          // receives the body, always zero terminated
    int   size;          // size of that buffer, at least 1

    // Filled in by the call
    int   status;        // e.g. 200
    int   length;        // bytes stored in body
    char  truncated;     // nonzero if the body didn't fit
};

// Both return NET_OK when a response arrived (check status), or an error.
// URL and data are ASCII: "http://host[:port][/path]"
int http_get(const char* url, struct http_response* resp);
int http_post(const char* url, const char* content_type, const char* data,
              struct http_response* resp);

// Print ASCII text on the C64 screen, in capitals
void http_print(const char* text);

#pragma compile("c64http.c")
#endif

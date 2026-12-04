#include <stdio.h>
#include <string.h>
#include "c64http.h"

#define REQUEST_MAX 256

static char request[REQUEST_MAX];
static int  request_len;
static char overflowed;

static char host[64];
static char chunk[64];
static int  chunk_len, chunk_pos;

static void add_char(char c)
{
    if (request_len < REQUEST_MAX)
        request[request_len++] = c;
    else
        overflowed = 1;
}

static void add(const char* s)
{
    while (*s)
        add_char(*s++);
}

static void add_number(unsigned n)
{
    char digits[5];
    char count = 0;
    do {
        digits[count++] = '0' + n % 10;
        n /= 10;
    } while (n);
    while (count)
        add_char(digits[--count]);
}

// Split "http://host[:port][/path]"
static int parse_url(const char* url, unsigned* port, const char** path)
{
    if (strncmp(url, "http://", 7) != 0)
        return HTTP_EURL;
    url += 7;

    char n = 0;
    while (*url && *url != ':' && *url != '/')
    {
        if (n >= sizeof(host) - 1)
            return HTTP_EURL;
        host[n++] = *url++;
    }
    host[n] = 0;
    if (n == 0)
        return HTTP_EURL;

    *port = 80;
    if (*url == ':')
    {
        url++;
        *port = 0;
        while (*url >= '0' && *url <= '9')
            *port = *port * 10 + (*url++ - '0');
    }

    if (*url && *url != '/')
        return HTTP_EURL;
    *path = *url ? url : "/";
    return NET_OK;
}

// Next byte of the response, or a NET_ error
static int next_byte(int s)
{
    if (chunk_pos == chunk_len)
    {
        int n = net_read(s, chunk, sizeof(chunk));
        if (n <= 0)
            return n ? n : NET_ECONN;
        chunk_len = n;
        chunk_pos = 0;
    }
    return (char)chunk[chunk_pos++];
}

// Read one header line without CR LF. Long lines are cut short.
static int read_line(int s, char* line, char size)
{
    char n = 0;
    for (;;)
    {
        int c = next_byte(s);
        if (c < 0)
            return c;
        if (c == '\n')
            break;
        if (c != '\r' && n < size - 1)
            line[n++] = c;
    }
    line[n] = 0;
    return n;
}

// prefix must be lower case. Written with an index on purpose: Oscar64 1.32.273
// miscompiled the pointer-stepping version at -O2.
static int starts_with_nocase(const char* line, const char* prefix)
{
    char i = 0;
    while (prefix[i])
    {
        char c = line[i];
        if (c >= 'A' && c <= 'Z')
            c |= 0x20;
        if (c != prefix[i])
            return 0;
        i++;
    }
    return 1;
}

static int read_response(int s, struct http_response* resp)
{
    char line[48];
    long content_length = -1;

    chunk_len = chunk_pos = 0;

    // Status line: HTTP/1.x NNN reason
    int n = read_line(s, line, sizeof(line));
    if (n < 0)
        return n;
    if (n < 12 || strncmp(line, "HTTP/", 5) != 0)
        return HTTP_EPROTO;
    resp->status = (line[9] - '0') * 100 + (line[10] - '0') * 10 + (line[11] - '0');

    // Headers end at the first empty line
    for (;;)
    {
        n = read_line(s, line, sizeof(line));
        if (n < 0)
            return n;
        if (n == 0)
            break;

        if (starts_with_nocase(line, "content-length:"))
        {
            const char* p = line + 15;
            while (*p == ' ')
                p++;
            content_length = 0;
            while (*p >= '0' && *p <= '9')
                content_length = content_length * 10 + (*p++ - '0');
        }
    }

    // Body. Without a Content-Length it ends when reading fails.
    for (long i = 0; content_length < 0 || i < content_length; i++)
    {
        int c = next_byte(s);
        if (c < 0)
        {
            if (content_length < 0 && (c == NET_ETIMEDOUT || c == NET_ECONN))
                break;
            return c;
        }
        if (resp->length < resp->size - 1)
            resp->body[resp->length++] = c;
        else
        {
            resp->truncated = 1;
            break;
        }
    }
    resp->body[resp->length] = 0;
    return NET_OK;
}

static int perform(const char* method, const char* url, const char* content_type,
                   const char* data, struct http_response* resp)
{
    struct net_addr addr;
    const char* path;

    if (!resp || !resp->body || resp->size < 1)
        return NET_EINVAL;
    resp->status = 0;
    resp->length = 0;
    resp->truncated = 0;
    resp->body[0] = 0;

    int rc = parse_url(url, &addr.port, &path);
    if (rc != NET_OK)
        return rc;
    addr.host = host;

    // HTTP/1.0, so the server won't use chunked encoding
    request_len = 0;
    overflowed = 0;
    add(method);
    add(" ");
    add(path);
    add(" HTTP/1.0\r\nHost: ");
    add(host);
    add(":");
    add_number(addr.port);
    add("\r\nConnection: close\r\n");
    if (data)
    {
        add("Content-Type: ");
        add(content_type);
        add("\r\nContent-Length: ");
        add_number(strlen(data));
        add("\r\n");
    }
    add("\r\n");
    if (overflowed)
        return HTTP_EURL;

    int s = net_socket(NET_AF_INET, NET_SOCK_STREAM, 0);
    if (s < 0)
        return s;

    rc = net_connect(s, &addr);
    if (rc == NET_OK)
    {
        rc = net_write(s, request, request_len);
        if (rc >= 0 && data && *data)       // an empty body sends nothing
            rc = net_write(s, data, strlen(data));
        if (rc >= 0)
            rc = read_response(s, resp);
    }
    net_close(s);
    return rc;
}

int http_get(const char* url, struct http_response* resp)
{
    return perform("GET", url, 0, 0, resp);
}

int http_post(const char* url, const char* content_type, const char* data,
              struct http_response* resp)
{
    if (!content_type || !data)
        return NET_EINVAL;
    return perform("POST", url, content_type, data, resp);
}

void http_print(const char* text)
{
    while (*text)
    {
        char c = *text++;
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
        if (c != '\r')
            putchar(c);
    }
}

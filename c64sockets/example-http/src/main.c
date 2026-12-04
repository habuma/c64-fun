// One HTTP GET and one HTTP POST, printing each reply.
#include <stdio.h>
#include "../../c64http.h"

#ifndef SERVER
#define SERVER "http://127.0.0.1:6464"
#endif

static char body[256];

static void show(const char* what, int rc, const struct http_response* resp)
{
    printf("%s: %d STATUS %d\n", what, rc, resp->status);
    if (rc == NET_OK)
    {
        http_print(resp->body);
        printf("\n");
        if (resp->truncated)
            printf("(CUT SHORT)\n");
    }
}

int main(void)
{
    if (net_init() != NET_OK)
    {
        printf("NO NETWORK DEVICE\n");
        return 1;
    }

    struct http_response resp = { body, sizeof(body) };

    int rc = http_get(SERVER "/hello", &resp);
    show("GET", rc, &resp);

    rc = http_post(SERVER "/ask", "text/plain", "what is a sprite?", &resp);
    show("POST", rc, &resp);

    printf("DONE\n");
    return 0;
}

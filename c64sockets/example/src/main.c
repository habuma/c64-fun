// Connects to a TCP server, sends two messages and prints each reply.
#include <stdio.h>
#include "../../c64sockets.h"

#ifndef SERVER_HOST
#define SERVER_HOST "127.0.0.1"
#endif
#define SERVER_PORT 6464

static char reply[128];

static void exchange(int s, const char* text, int len)
{
    int rc = net_write(s, text, len);
    printf("WRITE: %d\n", rc);
    if (rc < 0)
        return;

    int n = net_read(s, reply, sizeof(reply) - 1);
    printf("READ: %d\n", n);
    if (n > 0)
    {
        reply[n] = 0;
        printf("%s\n", reply);
    }
}

int main(void)
{
    int rc = net_init();
    printf("INIT: %d %s\n", rc, net_driver_name());
    if (rc != NET_OK)
        return 1;

    int s = net_socket(NET_AF_INET, NET_SOCK_STREAM, 0);
    struct net_addr server = { SERVER_HOST, SERVER_PORT };

    rc = net_connect(s, &server);
    printf("CONNECT: %d\n", rc);
    if (rc == NET_OK)
    {
        exchange(s, "FIRST\n", 6);
        // Pause 2 seconds, to catch anything that goes wrong between reads
        for (int i = 0; i < 120; i++)
        {
            char t = *(volatile char*)0xa2;
            while (*(volatile char*)0xa2 == t)
                ;
        }
        exchange(s, "SECOND\n", 7);
    }

    printf("CLOSE: %d\n", net_close(s));
    printf("DONE\n");
    return 0;
}

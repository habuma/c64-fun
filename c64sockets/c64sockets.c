#include <stddef.h>
#include "net_driver.h"

// The drivers built in are chosen in c64sockets.h

#ifdef NET_UCI
#include "driver_uci.h"
#endif
#ifdef NET_ETHERNET
#include "driver_ethernet.h"
#endif
#ifdef NET_WIC64
#include "driver_wic64.h"
#endif
#ifdef NET_MODEM
#include "driver_modem.h"
#endif

// Detection order: the least intrusive checks come first. Modem is last,
// because it can only be found by sending it characters.
static const struct net_driver* const drivers[] = {
#ifdef NET_UCI
    &uci_driver,
#endif
#ifdef NET_ETHERNET
    &ethernet_driver,
#endif
#ifdef NET_WIC64
    &wic64_driver,
#endif
#ifdef NET_MODEM
    &modem_driver,
#endif
};

#define DRIVER_COUNT (sizeof(drivers) / sizeof(drivers[0]))
#define THE_SOCKET   1

static const struct net_driver* drv;
static char opened;
static char connected;

int net_read_ticks = 600;

void net_set_timeout(int seconds)
{
    if (seconds > 0 && seconds <= 500)
        net_read_ticks = seconds * 60;
}

int net_init(void)
{
    drv = NULL;
    opened = 0;
    connected = 0;

    for (char i = 0; i < DRIVER_COUNT; i++)
    {
        if (drivers[i]->detect())
        {
            drv = drivers[i];
            return NET_OK;
        }
    }
    return NET_ENODEV;
}

const char* net_driver_name(void)
{
    return drv ? drv->name : "NONE";
}

int net_socket(int domain, int type, int protocol)
{
    if (!drv)
        return NET_ENODEV;
    if (domain != NET_AF_INET || type != NET_SOCK_STREAM || protocol != 0 || opened)
        return NET_EINVAL;

    opened = 1;
    return THE_SOCKET;
}

int net_connect(int s, const struct net_addr* addr)
{
    if (s != THE_SOCKET || !opened || connected || !addr || !addr->host)
        return NET_EINVAL;

    int rc = drv->connect(addr->host, addr->port);
    if (rc == NET_OK)
        connected = 1;
    return rc;
}

int net_write(int s, const void* buf, int len)
{
    if (s != THE_SOCKET || !connected || len < 0)
        return NET_EINVAL;
    return len ? drv->write((const char*)buf, len) : 0;
}

int net_read(int s, void* buf, int len)
{
    if (s != THE_SOCKET || !connected || len < 0)
        return NET_EINVAL;
    return len ? drv->read((char*)buf, len) : 0;
}

int net_close(int s)
{
    if (s != THE_SOCKET || !opened)
        return NET_EINVAL;

    int rc = connected ? drv->close() : NET_OK;
    opened = 0;
    connected = 0;
    return rc;
}

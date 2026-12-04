// c64sockets: a very small, Berkeley-style TCP client API for the C64.
//
// One connection at a time, client side only. net_init() detects the network
// hardware and selects the driver that every other call is delegated to.
#ifndef C64SOCKETS_H
#define C64SOCKETS_H

// Choose drivers with compiler switches (-dNAME). With no switch, the UCI
// (C64 Ultimate) and WiC64 drivers are built in. With any switch, only the
// drivers named are built in. This is here, not in c64sockets.c, so that
// programs can see which drivers they get.
#if !defined(NET_UCI) && !defined(NET_ETHERNET) && !defined(NET_WIC64) && !defined(NET_MODEM)
#define NET_UCI
#define NET_WIC64
#endif

#define NET_AF_INET      2
#define NET_SOCK_STREAM  1

// Return codes. Errors are negative.
#define NET_OK           0
#define NET_ENODEV      -1   // no supported network hardware
#define NET_EINVAL      -2   // bad argument or call out of order
#define NET_ECONN       -3   // could not connect, or connection lost
#define NET_ETIMEDOUT   -4   // no data, or the device stopped answering
#define NET_EOVERFLOW   -5   // device sent more than the receive buffer holds

// Like sockaddr_in, but with a host name or dotted address as text, because
// the network device does the name lookup.
struct net_addr
{
    const char* host;        // ASCII, e.g. "192.168.1.20"
    unsigned    port;
};

int  net_init(void);                                    // NET_OK or NET_ENODEV
const char* net_driver_name(void);

void net_set_timeout(int seconds);   // how long net_read waits (default 10)

int  net_socket(int domain, int type, int protocol);    // socket number or error
int  net_connect(int s, const struct net_addr* addr);   // NET_OK or error
int  net_write(int s, const void* buf, int len);        // bytes written or error
int  net_read(int s, void* buf, int len);               // bytes read or error
int  net_close(int s);

#pragma compile("c64sockets.c")
#endif

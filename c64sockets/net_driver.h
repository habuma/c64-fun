// What each hardware driver provides. Programs don't include this.
#ifndef NET_DRIVER_H
#define NET_DRIVER_H

#include "c64sockets.h"

struct net_driver
{
    const char* name;
    int (*detect)(void);    // nonzero if the hardware answers
    int (*connect)(const char* host, unsigned port);
    int (*write)(const char* buf, int len);
    int (*read)(char* buf, int len);
    int (*close)(void);
};

// Read timeout in 1/60 seconds, set by net_set_timeout
extern int net_read_ticks;

#endif

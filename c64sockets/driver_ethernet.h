#ifndef DRIVER_ETHERNET_H
#define DRIVER_ETHERNET_H

#include "net_driver.h"

extern const struct net_driver ethernet_driver;

#pragma compile("driver_ethernet.c")
#endif

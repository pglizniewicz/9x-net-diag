/*
 * IP addresses in use, their masks, gateways, DHCP servers and leases,
 * and the DNS servers. Needs net_load() and netreg_collect() first.
 */
#ifndef IPINFO_H
#define IPINFO_H

#include "netdata.h"

void ipinfo_collect(NetData *nd, Model *m);

#endif

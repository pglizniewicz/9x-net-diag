/*
 * The Computers page: one NK_STATION node per computer of the browse
 * list that browse_check kept in nd->station, with the steps on page
 * PG_CHECK, the rows Protocol.TCPIP, Protocol.NetBEUI and Protocol.IPX
 * (g_stationKey) and a verdict: OK when this computer gets an SMB1
 * dialect from it on tcp/139 and, when listed, its share list, Warning when the only
 * common protocol is NetBEUI or NetBIOS over IPX/SPX or when the share
 * list fails, Error when there is no common protocol or tcp/139 fails. A protocol is common when the other
 * computer answers on it and Client for Microsoft Networks is bound to
 * it here. Adds the row "Computers" to the Browsing record.
 */
#ifndef STATION_H
#define STATION_H

#include "netdata.h"
#include "collect.h"

#define STATION_NCOL    3
/* The row key and column title of protocol column i. */
extern const char *const g_stationKey[STATION_NCOL];
extern const char *const g_stationCol[STATION_NCOL];

/* cb gets id CK__N + i before and after computer i (collect.h). Whether
 * the shares are listed: shares (COLLECT_SHARES_*); with
 * COLLECT_SHARES_UI the remembered answer (settings.h) or, before the
 * first share list, ask(ctx, COLLECT_ASK_SHARES). The row
 * "Shares.Listing" of the Browsing record tells which. */
void station_run(const NetData *nd, Model *m, int shares, CollectProgress cb,
                 CollectAsk ask, void *ctx);

#endif

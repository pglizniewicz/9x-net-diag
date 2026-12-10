/*
 * The master browser check (CK_BROWSER): name query for WORKGROUP<1D>,
 * node status, NetBIOS session and SMB1 NEGOTIATE with our own sockets,
 * and the browse list through WNetOpenEnum. Writes the Browsing record
 * of the Model. Also the name service helpers of the WINS check.
 */
#ifndef BROWSE_H
#define BROWSE_H

#include "netdata.h"
#include "nbt.h"

/* Also keeps the browse list in nd->station for station_run. */
void browse_check(NetData *nd, Model *m, Node *c);

/* NetBIOS session and SMB1 NEGOTIATE on tcp/139. */
typedef struct {
    int   connErr;      /* of sk_connect */
    int   ssn;          /* -1 not tried, NBT_* */
    int   ssnCode;      /* NBT_NEGATIVE: the error code */
    int   neg;          /* -1 not tried, SMB_NEG_* */
    int   dialect;
    DWORD negStatus;
} SmbProbe;

/* Connects to ip on tcp/139, asks for a session to server<20> as
 * calling ("" = NETDIAG) and sends the NEGOTIATE of Windows 9x. Adds the
 * rows "<prefix>.Session", "<prefix>.SMB.Dialect" and
 * "<prefix>.SMB.Security" on page of r. */
void smb_probe(DWORD ip, const char *server, const char *calling, Record *r,
               int page, const char *prefix, SmbProbe *p);

/* "network path not found" and the like for an error of WNetOpenEnum
 * or WNetEnumResource; "error" for a code without a text. */
const char *wnet_error_text(DWORD e);

/* Name query for name<suffix> to 'to' (broadcast or unicast), 3 tries.
 * Returns the number of addresses (in found), 0 = no answer, -1 = send
 * failed, -2 = only negative answers (a name server answered). */
int nb_query(DWORD to, int broadcast, const char *name, BYTE suffix,
             DWORD *found, int cap);
/* Broadcast addresses of the own addresses, then 255.255.255.255;
 * returns the number. */
#define NB_MAX_TARGETS  (ND_MAX_IF + 1)
int nb_targets(const NetData *nd, DWORD *t);
/* Index in found[0..n-1] of the address to connect to: the first one in
 * a subnet of this computer, otherwise 0 (ip_pick_local). */
int nb_pick(const NetData *nd, const DWORD *found, int n);
/* Node status of 'to'; 1 = answered. */
int nb_status(DWORD to, NbStatus *st);
/* The exchange under both. */
int nb_ask(DWORD to, int broadcast, const BYTE *q, int qn, WORD trn,
           int status, DWORD *found, int cap, NbStatus *st);

#endif

/*
 * The NetBIOS interface of Windows (Netbios of NETAPI32.DLL): one LANA
 * number per NetBIOS transport and adapter. NetBIOS over TCP/IP has one
 * LANA for all adapters, NetBEUI one per adapter (the Dial-Up Adapter
 * included), NetBIOS over IPX/SPX one. Windows 95 numbers them at start,
 * so a number changes when a protocol is added (docs/VERIFY.md item 21);
 * the transport comes from the adapter status (nb_transport).
 *
 * NCBRESET is never sent: on Windows 9x the LANAs answer NCBASTAT
 * without it, and a reset of a LANA in use could drop the names of the
 * redirector and the server.
 */
#ifndef LANA_H
#define LANA_H

#include "nbt.h"

#define LANA_MAX        16
#define LANA_TIMEOUT    0x100   /* lana_status: no completion in time */

typedef struct {
    BYTE     num;
    int      rc;                /* NCBASTAT "*": NRC_* */
    NbAstat  hdr;
    NbStatus st;                /* registered names, adapter address */
    int      transport;         /* NB_TR_* */
} LanaInfo;

/* NCBENUM and the local NCBASTAT "*" of each LANA. Returns the number of
 * LANAs, -1 when there is no Netbios function, -2 when NCBENUM failed
 * (*enumRc = its return code). */
int lana_read(LanaInfo *l, int cap, int *enumRc);

/* Adapter status of name<suffix> through one LANA (asynchronous, polled,
 * cancelled after ms). A name of this computer is answered from the
 * local table at once. Returns NRC_GOODRET with *h and *st filled, the
 * NRC_* code of the failure (NRC_CMDTMO: nobody answered), or
 * LANA_TIMEOUT. */
int lana_status(BYTE lana, const char *name, BYTE suffix, DWORD ms,
                NbAstat *h, NbStatus *st);

/* 1 when the name with this suffix is registered as a unique name. */
int lana_has_unique(const NbStatus *st, const char *name, BYTE suffix);

/* 1 for the adapter address of the Dial-Up Adapter ("DEST..."), whose
 * NetBEUI LANA has no LAN behind it. */
int lana_is_dialup(const BYTE *mac);

/* "command timed out" and the like for an NRC_* code. */
const char *lana_rc_text(int rc);

#endif

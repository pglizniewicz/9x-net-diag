/*
 * What the collecting modules found, shared between them: adapters and
 * network components from the registry (netreg.c), the IP addresses in
 * use (ipinfo.c) and the master browser steps (browse.c). The Model
 * holds what the UI and the report show; NetData holds what the checks
 * need to decide.
 */
#ifndef NETDATA_H
#define NETDATA_H

#include "model.h"

#define ND_MAX_AD       16
#define ND_MAX_COMP     48
#define ND_MAX_BIND     8
#define ND_MAX_IF       8
#define ND_MAX_SRV      4       /* gateways, DNS or WINS servers */
#define ND_ID           64
#define ND_MAX_STATION  64      /* computers of the browse list */
#define ND_STATION_LEN  64

typedef struct {
    char  id[ND_ID];            /* below Enum\Network: "MSTCP\0001" */
    char  cls[16];              /* NetTrans, NetClient, NetService */
    char  desc[128];
    char  driver[ND_ID];        /* class key: "NetTrans\0001" */
    char  bind[ND_MAX_BIND][ND_ID];
    int   nBind;
    int   bound;                /* 1 = an adapter or component binds it */
} NdComp;

typedef struct {
    char  enumPath[160];        /* below HKLM\Enum */
    char  desc[128];
    char  hwid[128];
    char  driver[ND_ID];        /* class key: "Net\0001" */
    char  vxds[128];            /* DeviceVxDs of the class key */
    DWORD configFlags;
    DWORD csConfigFlags;        /* of the current hardware profile */
    int   isVirtual;
    int   present;              /* devnode found in Config Manager */
    DWORD devnode;
    DWORD status;
    DWORD problem;
    char  bind[ND_MAX_BIND][ND_ID];
    int   nBind;
    int   tcp;                  /* index of the bound MSTCP, -1 = none */
    /* TCP/IP settings of that binding (NetTrans class key) */
    int   dhcp;                 /* IPAddress missing or 0.0.0.0 */
    DWORD cfgIp;
    DWORD cfgMask;
    DWORD gw[ND_MAX_SRV];
    int   nGw;
    DWORD wins[ND_MAX_SRV];
    int   nWins;
    Node *node;
} NdAdapter;

/* One address in use. */
typedef struct {
    DWORD ip;
    DWORD mask;                 /* 0 = not known */
    char  desc[132];            /* registry name of the adapter, or the
                                   description of Windows */
    char  winDesc[132];         /* GetAdaptersInfo Description when desc is
                                   the registry name */
    BYTE  mac[8];
    int   macLen;
    int   dhcp;                 /* -1 = not known */
    DWORD dhcpServer;
    long  leaseExpires;         /* time_t, 0 = not known */
    DWORD gw[ND_MAX_SRV];
    int   nGw;
    DWORD wins[ND_MAX_SRV];
    int   nWins;
} NdIf;

typedef struct {
    int       is9x;
    int       enumRead;         /* HKLM\Enum was readable */
    int       cmRead;           /* Config Manager\Enum was readable */
    NdAdapter ad[ND_MAX_AD];
    int       nAd;
    NdComp    comp[ND_MAX_COMP];
    int       nComp;
    char      computer[64];
    char      workgroup[64];
    char      primaryLogon[128];
    /* MSTCP settings */
    int       enableDns;
    DWORD     dns[ND_MAX_SRV];
    int       nDns;
    /* addresses in use */
    NdIf      ifs[ND_MAX_IF];
    int       nIf;
    const char *ifSource;       /* "GetAdaptersInfo", "gethostbyname" */
    const char *dnsSource;      /* where nd->dns came from */
    int       winsockOk;
    int       udpOk;            /* socket(AF_INET, SOCK_DGRAM) worked */
    /* master browser */
    DWORD     master;           /* 0 = none found */
    char      masterName[16];
    /* the browse list of the workgroup (WNetOpenEnum) */
    int       browseRead;       /* 1 = WNetOpenEnum gave a list */
    char      station[ND_MAX_STATION][ND_STATION_LEN];
    int       nStation;
} NetData;

/* Index of the component with this id ("MSTCP\0001"), -1 = none. */
int nd_comp(const NetData *nd, const char *id);
/* 1 when the id names an instance of the component ("MSTCP\0001" is a
 * "MSTCP"). */
int nd_is(const char *id, const char *component);

#endif

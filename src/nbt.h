/*
 * Packets of the NetBIOS name service (RFC 1002 4.2, udp/137), the
 * NetBIOS session service (RFC 1002 4.3, tcp/139), the SMB1 NEGOTIATE
 * exchange and a DNS query (RFC 1035). Building and parsing only: no
 * Win32 call, so that the host tests can check them on captured
 * packets.
 *
 * IPv4 addresses are DWORDs in host order: 10.1.0.1 = 0x0A010001.
 */
#ifndef NBT_H
#define NBT_H

#include "strutil.h"

#define NB_PORT_NS      137
#define NB_PORT_SSN     139
#define DNS_PORT        53

#define NB_NAME_LEN     15      /* characters before the suffix byte */
#define NB_MAX_ADDR     8
#define NB_MAX_NAMES    32

/* NetBIOS name suffixes of the browser service. */
#define NB_SFX_WORKSTATION  0x00
#define NB_SFX_SERVER       0x20
#define NB_SFX_DMB          0x1B    /* domain master browser */
#define NB_SFX_LMB          0x1D    /* local master browser */
#define NB_SFX_BROWSER      0x1E    /* browser election group */
#define NB_SFX_MSBROWSE     0x01    /* with name "\x01\x02__MSBROWSE__\x02" */

/* The 16 bytes of a NetBIOS name: upper-cased, padded with blanks,
 * suffix last; the name "*" is padded with starFill instead. */
void nb_raw_name(BYTE *dst, const char *name, BYTE suffix, BYTE starFill);

/* Name query; broadcast sets the B flag. Returns the length (50), 0 when
 * cap is too small. */
int nbns_query(BYTE *buf, int cap, WORD trn, const char *name, BYTE suffix,
               int broadcast);
/* Node status request for "*" (the name every node answers). */
int nbns_status_query(BYTE *buf, int cap, WORD trn);

typedef struct {
    WORD  trn;
    int   rcode;        /* 0 = positive answer */
    int   nAddr;
    DWORD addr[NB_MAX_ADDR];
    int   group[NB_MAX_ADDR];   /* 1 = group name entry */
} NbnsAnswer;

/* Parses the answer to a name query. Returns 1 for a response to a name
 * query (positive or negative), 0 for anything else (also our own
 * broadcast that comes back). */
int nbns_parse_answer(const BYTE *p, int n, NbnsAnswer *a);

typedef struct {
    char  name[NB_NAME_LEN + 1];    /* trailing blanks removed */
    BYTE  suffix;
    WORD  flags;                    /* 0x8000 = group */
} NbName;

typedef struct {
    WORD   trn;
    int    nNames;
    NbName names[NB_MAX_NAMES];
    BYTE   mac[6];
    int    hasMac;
} NbStatus;

/* Parses a node status response. Returns 1 when it is one. */
int nbns_parse_status(const BYTE *p, int n, NbStatus *s);
/* The name with suffix of a status entry: "REAL98<20>"; the __MSBROWSE__
 * name is written as "__MSBROWSE__<01>". */
void nb_name_text(char *dst, int cap, const NbName *nm);
/* First unique name with the suffix, NULL when there is none. */
const NbName *nb_find(const NbStatus *s, BYTE suffix, int group);

/* The adapter status of the NetBIOS interface (NCBASTAT of Netbios in
 * NETAPI32.DLL): the ADAPTER_STATUS header of NB30.H (60 bytes) and its
 * NAME_BUFFER entries (18 bytes: name, number, flags). Only the names in
 * the registered state go into the NbStatus, with flags 0x8000 for a
 * group name as in a node status. */
#define NB_ASTAT_HEADER 60

/* NetBIOS transports of Windows 9x, told apart by the revision and type
 * in the adapter status (docs/VERIFY.md item 21). */
#define NB_TR_UNKNOWN   0
#define NB_TR_NBT       1       /* VNBT: NetBIOS over TCP/IP */
#define NB_TR_NETBEUI   2
#define NB_TR_IPX       3       /* NWNBLINK: NetBIOS over IPX/SPX */

typedef struct {
    BYTE  revMajor;
    BYTE  revMinor;
    BYTE  type;
    WORD  maxSess;
    int   nOther;               /* names not in the registered state */
} NbAstat;

/* Parses n bytes of an adapter status. VNBT leaves ncb_length at 0, so
 * n is the size of the buffer and the name count bounds the entries.
 * Returns 0 when n is shorter than the header. */
int nb_parse_astat(const BYTE *p, int n, NbAstat *h, NbStatus *s);
int nb_transport(const NbAstat *h);                 /* NB_TR_* */
const char *nb_transport_name(int transport);

/* Session request: called name with its suffix, calling name with
 * suffix 0x00. Returns the length (72). */
int nbt_session_request(BYTE *buf, int cap, const char *called,
                        BYTE calledSuffix, const char *calling);

/* Answer to a session request (4 or 5 bytes). */
#define NBT_POSITIVE    0
#define NBT_NEGATIVE    1       /* *code = error code (0x80...) */
#define NBT_RETARGET    2
#define NBT_BAD         3       /* not a session answer */
int  nbt_session_parse(const BYTE *p, int n, int *code);
const char *nbt_error_text(int code);

/* SMB1 NEGOTIATE with the dialects of the Windows 95/98 redirector, in a
 * session message (4-byte header). Returns the length. */
int smb_negotiate(BYTE *buf, int cap, WORD pid);

#define SMB_NEG_OK      0       /* dialect chosen */
#define SMB_NEG_NONE    1       /* dialect index 0xFFFF: none accepted */
#define SMB_NEG_ERROR   2       /* SMB1 error status */
#define SMB_NEG_SMB2    3       /* the server answered with SMB2 */
#define SMB_NEG_BAD     4       /* not an SMB answer */

typedef struct {
    int   result;       /* SMB_NEG_* */
    int   dialect;      /* index into the offered list */
    DWORD status;       /* SMB1 status, NT or DOS (class, code) */
    int   wordCount;
    BYTE  secMode;      /* NT LM 0.12 and LANMAN: SecurityMode */
    int   hasSecMode;
} SmbNeg;

/* p is one session message with its 4-byte header. */
int  smb_parse_negotiate(const BYTE *p, int n, SmbNeg *r);
const char *smb_dialect_name(int index);    /* NULL out of range */
int  smb_dialect_count(void);

/* DNS query for the NS records of the root (". IN NS"), recursion
 * desired. Returns the length (17). */
int dns_query_root(BYTE *buf, int cap, WORD id);
/* Returns 1 when p is a response with this id; rcode and ancount. */
int dns_parse(const BYTE *p, int n, WORD id, int *rcode, int *ancount);

/* "10.1.0.1" */
void ip_text(char *dst, int cap, DWORD ip);
/* Parses a dotted address; returns 0 when s is not one. */
int  ip_parse(const char *s, DWORD *ip);
/* Directed broadcast address of ip/mask. */
DWORD ip_broadcast(DWORD ip, DWORD mask);
/* The address of a name answer to connect to: the first of addr[0..n-1]
 * in the subnet of one of the own addresses ip[i]/mask[i] (a mask of 0
 * matches nothing), otherwise addr[0]. A Windows computer with two
 * network cards answers with the addresses of both, and the first one
 * need not be on the subnet of the asker (on the LAN: 169.254.113.138,
 * then 10.1.0.103). Returns the index, 0 when n < 1. */
int ip_pick_local(const DWORD *addr, int n, const DWORD *ip,
                  const DWORD *mask, int nIf);

#endif

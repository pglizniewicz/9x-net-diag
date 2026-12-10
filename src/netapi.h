/*
 * Network DLLs loaded at run time: WSOCK32, MPR, IPHLPAPI (Windows 98
 * and later), ICMP (with TCP/IP) and NETAPI32 (Netbios only). Windows 95 RTM without networking
 * lacks some of them; a missing DLL or function is a finding of the
 * diagnosis, not a load error of NETDIAG.EXE. Socket helpers on top of
 * WSOCK32 with explicit time limits.
 *
 * Addresses are DWORDs in host order (nbt.h).
 */
#ifndef NETAPI_H
#define NETAPI_H

#include "netdiag.h"
#include <winsock.h>
#include <winnetwk.h>
#include <iptypes.h>
#include <ipexport.h>
#include <nb30.h>

/* FIXED_INFO of GetNetworkParams (IPHLPAPI of Windows 98 and later).
 * The Open Watcom headers call it FIXED_INFO_W2KSP1 and declare
 * FIXED_INFO only for newer NTDDI_VERSION values, the MinGW headers the
 * other way round; the layout is the same. */
typedef struct {
    char            HostName[MAX_HOSTNAME_LEN + 4];
    char            DomainName[MAX_DOMAIN_NAME_LEN + 4];
    PIP_ADDR_STRING CurrentDnsServer;
    IP_ADDR_STRING  DnsServerList;
    UINT            NodeType;
    char            ScopeId[MAX_SCOPE_ID_LEN + 4];
    UINT            EnableRouting;
    UINT            EnableProxy;
    UINT            EnableDns;
} NdFixedInfo;

typedef struct {
    /* WSOCK32 */
    HMODULE ws;
    int     wsStarted;          /* WSAStartup succeeded */
    int     wsError;            /* its error, or the LoadLibrary error */
    WSADATA wsa;
    int     (PASCAL *WSAStartup)(WORD, LPWSADATA);
    int     (PASCAL *WSACleanup)(void);
    int     (PASCAL *WSAGetLastError)(void);
    SOCKET  (PASCAL *socket)(int, int, int);
    int     (PASCAL *closesocket)(SOCKET);
    int     (PASCAL *setsockopt)(SOCKET, int, int, const char *, int);
    int     (PASCAL *bind)(SOCKET, const struct sockaddr *, int);
    int     (PASCAL *sendto)(SOCKET, const char *, int, int,
                             const struct sockaddr *, int);
    int     (PASCAL *recvfrom)(SOCKET, char *, int, int, struct sockaddr *,
                               int *);
    int     (PASCAL *send)(SOCKET, const char *, int, int);
    int     (PASCAL *recv)(SOCKET, char *, int, int);
    int     (PASCAL *select)(int, fd_set *, fd_set *, fd_set *,
                             const struct timeval *);
    int     (PASCAL *connect)(SOCKET, const struct sockaddr *, int);
    int     (PASCAL *ioctlsocket)(SOCKET, long, u_long *);
    int     (PASCAL *gethostname)(char *, int);
    struct hostent *(PASCAL *gethostbyname)(const char *);
    /* MPR */
    HMODULE mpr;
    DWORD   (APIENTRY *WNetOpenEnumA)(DWORD, DWORD, DWORD, LPNETRESOURCEA,
                                      LPHANDLE);
    DWORD   (APIENTRY *WNetEnumResourceA)(HANDLE, LPDWORD, LPVOID, LPDWORD);
    DWORD   (APIENTRY *WNetCloseEnum)(HANDLE);
    DWORD   (APIENTRY *WNetGetLastErrorA)(LPDWORD, LPSTR, DWORD, LPSTR,
                                          DWORD);
    /* IPHLPAPI */
    HMODULE iph;
    DWORD   (WINAPI *GetAdaptersInfo)(PIP_ADAPTER_INFO, PULONG);
    DWORD   (WINAPI *GetNetworkParams)(NdFixedInfo *, PULONG);
    /* ICMP */
    HMODULE icmp;
    HANDLE  (WINAPI *IcmpCreateFile)(void);
    BOOL    (WINAPI *IcmpCloseHandle)(HANDLE);
    DWORD   (WINAPI *IcmpSendEcho)(HANDLE, DWORD, LPVOID, WORD,
                                   PIP_OPTION_INFORMATION, LPVOID, DWORD,
                                   DWORD);
    /* NETAPI32: on Windows 9x only Netbios, which NETBIOS.DLL serves */
    HMODULE nb;
    UCHAR   (APIENTRY *Netbios)(PNCB);
} NetApi;

extern NetApi g_net;

/* Loads the DLLs and calls WSAStartup once per process; later calls do
 * nothing. The DLLs stay loaded until the process ends, because a
 * WNetOpenEnumA that does not return keeps MPR in use. */
void net_load(void);
int  net_has_winsock(void);     /* WSAStartup succeeded */

/* Socket helpers; times in milliseconds. */
SOCKET sk_udp(int broadcast);           /* INVALID_SOCKET on failure */
int    sk_sendto(SOCKET s, DWORD ip, int port, const BYTE *p, int n);
/* Waits up to ms for one datagram; returns its length, 0 on timeout, -1
 * on error. from may be NULL. */
int    sk_recvfrom(SOCKET s, BYTE *p, int cap, DWORD *from, DWORD ms);
/* TCP connection with a time limit; INVALID_SOCKET with *err set
 * (WSAECONNREFUSED, WSAETIMEDOUT, ...) on failure. */
SOCKET sk_connect(DWORD ip, int port, DWORD ms, int *err);
int    sk_send_all(SOCKET s, const BYTE *p, int n);
/* One NetBIOS session message (4-byte header and body) within ms;
 * returns its length, 0 on timeout, -1 when the connection closed. */
int    sk_recv_msg(SOCKET s, BYTE *p, int cap, DWORD ms);
void   sk_close(SOCKET s);
/* One ICMP echo through ICMP.DLL: 1 = answer (*rtt in ms), 0 = none,
 * -1 = no ICMP.DLL. */
int    net_ping(DWORD ip, DWORD ms, DWORD *rtt);
/* "connection refused" and the like for a WSAE* code. */
const char *sk_error_text(int err);

#endif

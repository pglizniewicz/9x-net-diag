/*
 * Network DLLs loaded at run time and socket helpers. See netapi.h.
 */
#include "netapi.h"
#include "strutil.h"

NetApi g_net;
static int s_loaded;

typedef FARPROC *ProcSlot;

/* Resolves names[i] into slots[i]; a missing function leaves the slot
 * NULL. Returns 1 when all were found. */
static int get_procs(HMODULE h, const char *const *names, ProcSlot *slots,
                     int n)
{
    int i, all = 1;

    for (i = 0; i < n; i++) {
        *slots[i] = h != NULL ? GetProcAddress(h, names[i]) : NULL;
        if (*slots[i] == NULL)
            all = 0;
    }
    return all;
}

static void load_winsock(void)
{
    static const char *const names[] = {
        "WSAStartup", "WSACleanup", "WSAGetLastError", "socket",
        "closesocket", "setsockopt", "bind", "sendto", "recvfrom", "send",
        "recv", "select", "connect", "ioctlsocket", "gethostname",
        "gethostbyname"
    };
    ProcSlot slots[16];
    int ok;

    slots[0] = (ProcSlot)&g_net.WSAStartup;
    slots[1] = (ProcSlot)&g_net.WSACleanup;
    slots[2] = (ProcSlot)&g_net.WSAGetLastError;
    slots[3] = (ProcSlot)&g_net.socket;
    slots[4] = (ProcSlot)&g_net.closesocket;
    slots[5] = (ProcSlot)&g_net.setsockopt;
    slots[6] = (ProcSlot)&g_net.bind;
    slots[7] = (ProcSlot)&g_net.sendto;
    slots[8] = (ProcSlot)&g_net.recvfrom;
    slots[9] = (ProcSlot)&g_net.send;
    slots[10] = (ProcSlot)&g_net.recv;
    slots[11] = (ProcSlot)&g_net.select;
    slots[12] = (ProcSlot)&g_net.connect;
    slots[13] = (ProcSlot)&g_net.ioctlsocket;
    slots[14] = (ProcSlot)&g_net.gethostname;
    slots[15] = (ProcSlot)&g_net.gethostbyname;

    g_net.ws = LoadLibraryA("wsock32.dll");
    if (g_net.ws == NULL) {
        g_net.wsError = (int)GetLastError();
        return;
    }
    ok = get_procs(g_net.ws, names, slots, (int)SI_COUNTOF(names));
    if (!ok) {
        g_net.wsError = ERROR_PROC_NOT_FOUND;
        return;
    }
    g_net.wsError = g_net.WSAStartup(0x0101, &g_net.wsa);
    g_net.wsStarted = g_net.wsError == 0;
}

void net_load(void)
{
    static const char *const mprNames[] = {
        "WNetOpenEnumA", "WNetEnumResourceA", "WNetCloseEnum",
        "WNetGetLastErrorA"
    };
    static const char *const iphNames[] = {
        "GetAdaptersInfo", "GetNetworkParams"
    };
    static const char *const icmpNames[] = {
        "IcmpCreateFile", "IcmpCloseHandle", "IcmpSendEcho"
    };
    static const char *const nbNames[] = { "Netbios" };
    ProcSlot slots[4];

    if (s_loaded)
        return;
    s_loaded = 1;
    load_winsock();

    g_net.mpr = LoadLibraryA("mpr.dll");
    slots[0] = (ProcSlot)&g_net.WNetOpenEnumA;
    slots[1] = (ProcSlot)&g_net.WNetEnumResourceA;
    slots[2] = (ProcSlot)&g_net.WNetCloseEnum;
    slots[3] = (ProcSlot)&g_net.WNetGetLastErrorA;
    if (!get_procs(g_net.mpr, mprNames, slots, 4))
        g_net.WNetOpenEnumA = NULL;

    g_net.iph = LoadLibraryA("iphlpapi.dll");
    slots[0] = (ProcSlot)&g_net.GetAdaptersInfo;
    slots[1] = (ProcSlot)&g_net.GetNetworkParams;
    get_procs(g_net.iph, iphNames, slots, 2);

    g_net.icmp = LoadLibraryA("icmp.dll");
    slots[0] = (ProcSlot)&g_net.IcmpCreateFile;
    slots[1] = (ProcSlot)&g_net.IcmpCloseHandle;
    slots[2] = (ProcSlot)&g_net.IcmpSendEcho;
    if (!get_procs(g_net.icmp, icmpNames, slots, 3))
        g_net.IcmpSendEcho = NULL;

    g_net.nb = LoadLibraryA("netapi32.dll");
    slots[0] = (ProcSlot)&g_net.Netbios;
    get_procs(g_net.nb, nbNames, slots, 1);
}

int net_has_winsock(void)
{
    return g_net.wsStarted;
}

static WORD swap16(WORD v)
{
    return (WORD)((v >> 8) | (v << 8));
}

static DWORD swap32(DWORD v)
{
    return (v >> 24) | ((v >> 8) & 0xFF00) | ((v << 8) & 0xFF0000)
         | (v << 24);
}

static void sk_addr(struct sockaddr_in *a, DWORD ip, int port)
{
    mem_zero(a, sizeof(*a));
    a->sin_family = AF_INET;
    a->sin_port = swap16((WORD)port);
    a->sin_addr.s_addr = swap32(ip);
}

SOCKET sk_udp(int broadcast)
{
    struct sockaddr_in a;
    SOCKET s;
    BOOL on = TRUE;

    if (!g_net.wsStarted)
        return INVALID_SOCKET;
    s = g_net.socket(AF_INET, SOCK_DGRAM, 0);
    if (s == INVALID_SOCKET)
        return s;
    if (broadcast)
        g_net.setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&on,
                         sizeof(on));
    /* An explicit bind to an ephemeral port: Windows 95 needs a bound
     * socket before recvfrom. */
    sk_addr(&a, 0, 0);
    g_net.bind(s, (const struct sockaddr *)&a, sizeof(a));
    return s;
}

int sk_sendto(SOCKET s, DWORD ip, int port, const BYTE *p, int n)
{
    struct sockaddr_in a;

    sk_addr(&a, ip, port);
    return g_net.sendto(s, (const char *)p, n, 0,
                        (const struct sockaddr *)&a, sizeof(a)) == n;
}

/* 1 when s is readable (or writable) within ms, 0 on timeout, -1 on
 * error. */
static int sk_wait(SOCKET s, DWORD ms, int write, int *failed)
{
    fd_set rw, ex;
    struct timeval tv;
    int r;

    FD_ZERO(&rw);
    FD_ZERO(&ex);
    FD_SET(s, &rw);
    FD_SET(s, &ex);
    tv.tv_sec = (long)(ms / 1000);
    tv.tv_usec = (long)((ms % 1000) * 1000);
    r = g_net.select(0, write ? NULL : &rw, write ? &rw : NULL, &ex, &tv);
    if (failed != NULL)
        *failed = r > 0 && ex.fd_count > 0;
    if (r < 0)
        return -1;
    /* select leaves only the ready sockets in the sets; there is one
     * socket, so a count of 1 is it (no FD_ISSET: it would import
     * __WSAFDIsSet). */
    return r > 0 && (rw.fd_count > 0 || ex.fd_count > 0) ? 1 : 0;
}

int sk_recvfrom(SOCKET s, BYTE *p, int cap, DWORD *from, DWORD ms)
{
    struct sockaddr_in a;
    int len = sizeof(a), r;

    r = sk_wait(s, ms, 0, NULL);
    if (r <= 0)
        return r;
    r = g_net.recvfrom(s, (char *)p, cap, 0, (struct sockaddr *)&a, &len);
    if (r < 0)
        return -1;
    if (from != NULL)
        *from = swap32(a.sin_addr.s_addr);
    return r;
}

SOCKET sk_connect(DWORD ip, int port, DWORD ms, int *err)
{
    struct sockaddr_in a;
    u_long nb = 1;
    SOCKET s;
    int r, failed = 0;

    *err = 0;
    if (!g_net.wsStarted) {
        *err = WSANOTINITIALISED;
        return INVALID_SOCKET;
    }
    s = g_net.socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) {
        *err = g_net.WSAGetLastError();
        return s;
    }
    g_net.ioctlsocket(s, FIONBIO, &nb);
    sk_addr(&a, ip, port);
    if (g_net.connect(s, (const struct sockaddr *)&a, sizeof(a)) != 0) {
        r = g_net.WSAGetLastError();
        if (r != WSAEWOULDBLOCK) {
            *err = r;
            g_net.closesocket(s);
            return INVALID_SOCKET;
        }
        r = sk_wait(s, ms, 1, &failed);
        if (r <= 0 || failed) {
            /* Windows reports a refused connection in the exception set;
             * the reason is not read back (SO_ERROR), the usual one is
             * named. */
            *err = r == 0 ? WSAETIMEDOUT : WSAECONNREFUSED;
            g_net.closesocket(s);
            return INVALID_SOCKET;
        }
    }
    nb = 0;
    g_net.ioctlsocket(s, FIONBIO, &nb);
    return s;
}

int sk_send_all(SOCKET s, const BYTE *p, int n)
{
    int r, done = 0;

    while (done < n) {
        r = g_net.send(s, (const char *)p + done, n - done, 0);
        if (r <= 0)
            return 0;
        done += r;
    }
    return 1;
}

int sk_recv_msg(SOCKET s, BYTE *p, int cap, DWORD ms)
{
    DWORD start = GetTickCount(), spent;
    int got = 0, want = 4, r;

    while (got < want) {
        spent = GetTickCount() - start;
        if (spent >= ms)
            return 0;
        r = sk_wait(s, ms - spent, 0, NULL);
        if (r < 0)
            return -1;
        if (r == 0)
            return 0;
        r = g_net.recv(s, (char *)p + got, cap - got, 0);
        if (r <= 0)
            return got > 0 ? got : -1;
        got += r;
        if (got >= 4) {
            want = 4 + (int)((((DWORD)p[1] & 1) << 16) | ((DWORD)p[2] << 8)
                             | p[3]);
            if (want > cap)
                want = cap;
        }
    }
    return got;
}

void sk_close(SOCKET s)
{
    if (s != INVALID_SOCKET)
        g_net.closesocket(s);
}

const char *sk_error_text(int err)
{
    switch (err) {
    case WSAECONNREFUSED:   return "connection refused";
    case WSAETIMEDOUT:      return "no answer (timeout)";
    case WSAEHOSTUNREACH:   return "host unreachable";
    case WSAENETUNREACH:    return "network unreachable";
    case WSAENETDOWN:       return "network is down";
    case WSANOTINITIALISED: return "Winsock not started";
    case WSAEAFNOSUPPORT:   return "TCP/IP not available";
    default:                return "socket error";
    }
}

int net_ping(DWORD ip, DWORD ms, DWORD *rtt)
{
    BYTE reply[sizeof(ICMP_ECHO_REPLY) + 64];
    BYTE data[32];
    const ICMP_ECHO_REPLY *r;
    HANDLE h;
    DWORD n;
    int i;

    *rtt = 0;
    if (g_net.IcmpSendEcho == NULL)
        return -1;
    h = g_net.IcmpCreateFile();
    if (h == INVALID_HANDLE_VALUE || h == NULL)
        return -1;
    for (i = 0; i < (int)sizeof(data); i++)
        data[i] = (BYTE)('a' + i % 23);
    mem_zero(reply, sizeof(reply));
    r = (const ICMP_ECHO_REPLY *)reply;
    n = g_net.IcmpSendEcho(h, swap32(ip), data, sizeof(data), NULL, reply,
                           sizeof(reply), ms);
    g_net.IcmpCloseHandle(h);
    if (n == 0 || r->Status != 0)
        return 0;
    *rtt = r->RoundTripTime;
    return 1;
}

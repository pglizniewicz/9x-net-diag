/*
 * The master browser check. See browse.h.
 *
 * Two paths. Our own sockets give the reason: a broadcast name query
 * for WORKGROUP<1D> (the local master browser), a node status request
 * to the address that answered, a NetBIOS session to its server name
 * <20> on tcp/139 and an SMB1 NEGOTIATE with the dialects of the
 * Windows 9x redirector. A master browser that accepts none of them
 * (Samba with "server min protocol" above NT1, Windows 10 without SMB1)
 * cannot give a Windows 9x client the browse list. The verdict comes
 * from Windows itself: WNetOpenEnum on the workgroup of the "Microsoft
 * Network" provider, which is what Network Neighborhood shows.
 *
 * The NetBIOS interface (lana.h) adds what the sockets cannot see.
 * Windows 95 sends its node status answers to udp/137 instead of the
 * port that asked, and does not answer its own WORKGROUP<1D> query. So
 * the names of a Windows 95 master come through NCBASTAT on the LANA of
 * NetBIOS over TCP/IP (VNBT asks from udp/137), and a master on this
 * computer shows in the local name table of that LANA. The
 * browser runs on every transport: the LANAs of NetBEUI and NetBIOS over
 * IPX/SPX have masters of their own, which are reported per LANA.
 */
#include "browse.h"
#include "netapi.h"
#include "nbt.h"
#include "lana.h"

#define NB_TRIES        3
#define NB_WAIT_MS      750
#define SSN_WAIT_MS     3000
#define WNET_WAIT_MS    30000
#define MAX_SERVERS     64
#define MAX_GROUPS      32
#define NAME_LEN        64
#define LANA_WAIT_MS    4000

static WORD s_trn = 0x4E44;

int nb_ask(DWORD to, int broadcast, const BYTE *q, int qn, WORD trn,
           int status, DWORD *found, int cap, NbStatus *st)
{
    BYTE ans[1024];
    NbnsAnswer a;
    SOCKET s;
    DWORD from, start, spent;
    int try_, n, got = 0, i, j, positive = 0;

    s = sk_udp(broadcast);
    if (s == INVALID_SOCKET)
        return -1;
    for (try_ = 0; try_ < NB_TRIES && got == 0 && !positive; try_++) {
        if (!sk_sendto(s, to, NB_PORT_NS, q, qn)) {
            sk_close(s);
            return -1;
        }
        start = GetTickCount();
        /* the clock is read once per pass: a second read could pass
         * NB_WAIT_MS and make the rest wrap around */
        while ((spent = GetTickCount() - start) < NB_WAIT_MS) {
            n = sk_recvfrom(s, ans, sizeof(ans), &from, NB_WAIT_MS - spent);
            if (n <= 0)
                break;
            if (status) {
                if (nbns_parse_status(ans, n, st) && st->trn == trn) {
                    got = 1;
                    break;
                }
                continue;
            }
            if (!nbns_parse_answer(ans, n, &a) || a.trn != trn)
                continue;
            if (a.rcode != 0) {
                positive = 1;   /* a negative answer: a server is there */
                continue;
            }
            for (i = 0; i < a.nAddr; i++) {
                for (j = 0; j < got && found[j] != a.addr[i]; j++)
                    ;
                if (j == got && got < cap)
                    found[got++] = a.addr[i];
            }
            if (!broadcast && got > 0)
                break;
        }
    }
    sk_close(s);
    if (status)
        return got;
    return got > 0 ? got : (positive ? -2 : 0);
}

int nb_query(DWORD to, int broadcast, const char *name, BYTE suffix,
             DWORD *found, int cap)
{
    BYTE q[64];
    WORD trn = s_trn++;
    int n = nbns_query(q, sizeof(q), trn, name, suffix, broadcast);

    return nb_ask(to, broadcast, q, n, trn, 0, found, cap, NULL);
}

int nb_status(DWORD to, NbStatus *st)
{
    BYTE q[64];
    WORD trn = s_trn++;
    int n = nbns_status_query(q, sizeof(q), trn);

    return nb_ask(to, 0, q, n, trn, 1, NULL, 0, st) > 0;
}

/* --- the Windows path: WNetOpenEnum in a thread of its own --- */

typedef struct {
    char  workgroup[NAME_LEN];
    DWORD error;                /* of the step that failed */
    char  step[48];             /* which call failed */
    char  extError[256];        /* WNetGetLastErrorA text */
    char  provider[NAME_LEN];
    char  groups[MAX_GROUPS][NAME_LEN];
    int   nGroups;
    int   foundGroup;
    char  servers[MAX_SERVERS][NAME_LEN];
    int   nServers;
    int   done;
    LONG  abandoned;            /* the waiting side gave up: the thread
                                 * frees the block */
    /* the container to open next, with copies of its strings: an
     * abandoned thread can still run beside the one of the next run */
    NETRESOURCEA found;
    char  foundName[NAME_LEN];
    char  foundProv[NAME_LEN];
    int   hasFound;
} WnetJob;

#define WNET_BUF    16384

/* Enumerates the children of nr (NULL = the top). each(job, child)
 * gets every NETRESOURCE. Returns 0 or the error. The buffer is on the
 * heap: the code is built without stack probes (-s), and a 16 KB frame
 * could step past the guard page of the thread stack. */
static DWORD wnet_children(WnetJob *job, NETRESOURCEA *nr,
                           void (*each)(WnetJob *, const NETRESOURCEA *),
                           const char *step)
{
    BYTE *buf;
    HANDLE h;
    DWORD r, count, size, i;

    buf = (BYTE *)mem_alloc(WNET_BUF);
    if (buf == NULL) {
        s_fmt(job->step, sizeof(job->step), "out of memory (%s)",
              (LPSTR)step);
        return ERROR_NOT_ENOUGH_MEMORY;
    }
    r = g_net.WNetOpenEnumA(RESOURCE_GLOBALNET, RESOURCETYPE_ANY, 0, nr, &h);
    if (r != NO_ERROR) {
        s_fmt(job->step, sizeof(job->step), "WNetOpenEnum (%s)",
              (LPSTR)step);
        mem_free(buf);
        return r;
    }
    for (;;) {
        count = 0xFFFFFFFF;
        size = WNET_BUF;
        r = g_net.WNetEnumResourceA(h, &count, buf, &size);
        if (r == ERROR_NO_MORE_ITEMS) {
            r = NO_ERROR;
            break;
        }
        if (r != NO_ERROR) {
            s_fmt(job->step, sizeof(job->step), "WNetEnumResource (%s)",
                  (LPSTR)step);
            break;
        }
        for (i = 0; i < count; i++)
            each(job, &((NETRESOURCEA *)buf)[i]);
    }
    g_net.WNetCloseEnum(h);
    mem_free(buf);
    return r;
}

static void each_top(WnetJob *job, const NETRESOURCEA *r)
{
    /* the "Microsoft Network" provider container */
    if (!job->hasFound && r->lpProvider != NULL
        && s_findi(r->lpProvider, "Microsoft") != NULL
        && s_findi(r->lpProvider, "Family") == NULL
        && (r->dwUsage & RESOURCEUSAGE_CONTAINER)) {
        job->found = *r;
        s_cpy(job->foundName, r->lpRemoteName ? r->lpRemoteName : "",
              sizeof(job->foundName));
        s_cpy(job->foundProv, r->lpProvider, sizeof(job->foundProv));
        job->found.lpRemoteName = r->lpRemoteName ? job->foundName : NULL;
        job->found.lpProvider = job->foundProv;
        job->found.lpLocalName = NULL;
        job->found.lpComment = NULL;
        job->hasFound = 1;
        s_cpy(job->provider, r->lpProvider, sizeof(job->provider));
    }
}

static void each_group(WnetJob *job, const NETRESOURCEA *r)
{
    const char *name = r->lpRemoteName != NULL ? r->lpRemoteName : "";

    if (job->nGroups < MAX_GROUPS)
        s_cpy(job->groups[job->nGroups++], name, NAME_LEN);
    if (!job->foundGroup && s_eqi(name, job->workgroup)) {
        job->foundGroup = 1;
        job->found = *r;
        s_cpy(job->foundName, name, sizeof(job->foundName));
        job->found.lpRemoteName = job->foundName;
        job->found.lpProvider = job->foundProv;
        job->found.lpLocalName = NULL;
        job->found.lpComment = NULL;
    }
}

static void each_server(WnetJob *job, const NETRESOURCEA *r)
{
    const char *name = r->lpRemoteName != NULL ? r->lpRemoteName : "";

    while (*name == '\\')
        name++;
    if (job->nServers < MAX_SERVERS)
        s_cpy(job->servers[job->nServers++], name, NAME_LEN);
}

static void wnet_error(WnetJob *job)
{
    char prov[NAME_LEN];
    DWORD ext = 0;

    job->extError[0] = 0;
    if (job->error == ERROR_EXTENDED_ERROR && g_net.WNetGetLastErrorA != NULL)
        g_net.WNetGetLastErrorA(&ext, job->extError, sizeof(job->extError),
                                prov, sizeof(prov));
}

static DWORD WINAPI wnet_thread(LPVOID arg)
{
    WnetJob *job = (WnetJob *)arg;
    NETRESOURCEA nr;

    job->hasFound = 0;
    job->error = wnet_children(job, NULL, each_top, "Entire Network");
    if (job->error == NO_ERROR && !job->hasFound) {
        job->error = ERROR_NO_NETWORK;
        s_cpy(job->step, "no Microsoft Network provider", sizeof(job->step));
    }
    if (job->error == NO_ERROR) {
        nr = job->found;
        job->error = wnet_children(job, &nr, each_group, "workgroups");
    }
    if (job->error == NO_ERROR && !job->foundGroup) {
        /* the workgroup may still be opened by name */
        mem_zero(&job->found, sizeof(job->found));
        job->found.dwScope = RESOURCE_GLOBALNET;
        job->found.dwType = RESOURCETYPE_ANY;
        job->found.dwDisplayType = RESOURCEDISPLAYTYPE_DOMAIN;
        job->found.dwUsage = RESOURCEUSAGE_CONTAINER;
        s_cpy(job->foundName, job->workgroup, sizeof(job->foundName));
        job->found.lpRemoteName = job->foundName;
        job->found.lpProvider = job->foundProv;
    }
    if (job->error == NO_ERROR) {
        nr = job->found;
        job->error = wnet_children(job, &nr, each_server, "servers");
    }
    wnet_error(job);
    job->done = 1;
    if (InterlockedExchange(&job->abandoned, 1) == 1)
        mem_free(job);
    return 0;
}

const char *wnet_error_text(DWORD e)
{
    switch (e) {
    case NO_ERROR:                  return "no error";
    case ERROR_NO_NETWORK:          return "no network (ERROR_NO_NETWORK)";
    case ERROR_BAD_NETPATH:         return "network path not found";
    case ERROR_NOT_CONTAINER:       return "not a container";
    case ERROR_EXTENDED_ERROR:      return "network provider error";
    case ERROR_INVALID_PARAMETER:   return "invalid parameter";
    case ERROR_ACCESS_DENIED:       return "access denied";
    case 50:                        return "request not supported "
                                           "(ERROR_NOT_SUPPORTED)";
    case 66:                        return "incorrect network resource type "
                                           "(ERROR_BAD_DEV_TYPE)";
    case 86:                        return "wrong password "
                                           "(ERROR_INVALID_PASSWORD)";
    case 1326:                      return "logon failure "
                                           "(ERROR_LOGON_FAILURE)";
    case 6118:                      return "no browser servers found "
                                           "(ERROR_NO_BROWSER_SERVERS_FOUND)";
    case 1231:                      return "network location cannot be reached";
    case 2:                         return "not found";
    case 67:                        return "network name not found "
                                           "(ERROR_BAD_NET_NAME)";
    case 1203:                      return "no network or bad path "
                                           "(ERROR_NO_NET_OR_BAD_PATH)";
    case 1223:                      return "cancelled (ERROR_CANCELLED)";
    case 1245:                      return "not logged on to the network "
                                           "(ERROR_NOT_LOGGED_ON)";
    case ERROR_NOT_ENOUGH_MEMORY:   return "out of memory";
    default:                        return "error";
    }
}

/* Runs the Windows path; returns the job (to free) or NULL when it did
 * not finish in time or could not start. *timeout = 1 on time-out. */
static WnetJob *wnet_run(const char *workgroup, int *timeout)
{
    WnetJob *job;
    HANDLE th;
    DWORD tid;

    *timeout = 0;
    job = (WnetJob *)mem_alloc(sizeof(WnetJob));
    if (job == NULL)
        return NULL;
    s_cpy(job->workgroup, workgroup, sizeof(job->workgroup));
    th = CreateThread(NULL, SI_THREAD_STACK, wnet_thread, job, 0, &tid);
    if (th == NULL) {
        mem_free(job);
        return NULL;
    }
    if (WaitForSingleObject(th, WNET_WAIT_MS) != WAIT_OBJECT_0) {
        CloseHandle(th);
        if (InterlockedExchange(&job->abandoned, 1) == 1)
            mem_free(job);      /* it ended just now */
        *timeout = 1;
        return NULL;
    }
    CloseHandle(th);
    return job;
}

/* --- the check --- */

static int is_usable(DWORD ip)
{
    return ip != 0 && (ip >> 24) != 127;
}

static void add_ip_row(Record *r, const char *key, DWORD ip)
{
    char t[20];

    ip_text(t, sizeof(t), ip);
    rec_add(r, PG_BROWSING, key, t);
}

int nb_targets(const NetData *nd, DWORD *t)
{
    DWORD b;
    int i, j, n = 0;

    for (i = 0; i < nd->nIf; i++) {
        if (!is_usable(nd->ifs[i].ip) || nd->ifs[i].mask == 0)
            continue;
        b = ip_broadcast(nd->ifs[i].ip, nd->ifs[i].mask);
        for (j = 0; j < n && t[j] != b; j++)
            ;
        if (j == n && n < NB_MAX_TARGETS - 1)
            t[n++] = b;
    }
    t[n++] = 0xFFFFFFFFUL;
    return n;
}

int nb_pick(const NetData *nd, const DWORD *found, int n)
{
    DWORD ip[ND_MAX_IF], mask[ND_MAX_IF];
    int i, k = 0;

    mem_zero(ip, sizeof(ip));
    mem_zero(mask, sizeof(mask));
    for (i = 0; i < nd->nIf && k < ND_MAX_IF; i++)
        if (is_usable(nd->ifs[i].ip)) {
            ip[k] = nd->ifs[i].ip;
            mask[k++] = nd->ifs[i].mask;
        }
    return ip_pick_local(found, n, ip, mask, k);
}

static int is_own(const NetData *nd, DWORD ip)
{
    int i;

    for (i = 0; i < nd->nIf; i++)
        if (nd->ifs[i].ip == ip)
            return 1;
    return 0;
}

/* What the LANAs tell the check. */
typedef struct {
    int      n;                 /* LANAs read, < 0 none (lana_read) */
    int      nbt;               /* index of the NetBIOS over TCP/IP LANA,
                                   -1 = none */
    int      nbtSelf;           /* WORKGROUP<1D> registered there */
    char     other[96];         /* a master on another transport */
    LanaInfo l[LANA_MAX];
} Lanas;

/* The adapter of a LANA, by its adapter address. */
static void lana_adapter(const NetData *nd, const BYTE *mac, char *dst,
                         int cap)
{
    int i;

    if (lana_is_dialup(mac)) {
        s_cpy(dst, "Dial-Up Adapter", cap);
        return;
    }
    for (i = 0; i < nd->nIf; i++)
        if (nd->ifs[i].macLen == 6 && nd->ifs[i].desc[0]
            && mem_equal(nd->ifs[i].mac, mac, 6)) {
            s_cpy(dst, nd->ifs[i].desc, cap);
            return;
        }
    s_fmt(dst, cap, "adapter %02X-%02X-%02X-%02X-%02X-%02X", mac[0],
          mac[1], mac[2], mac[3], mac[4], mac[5]);
}

/* One row per LANA, and its master browser: this computer when the
 * name is in the local table; on NetBEUI and IPX/SPX an NCBASTAT of
 * WORKGROUP<1D>; on TCP/IP the sockets of own_steps ask. */
static void lana_rows(const NetData *nd, Record *r, Lanas *la)
{
    LanaInfo *l;
    NbAstat h;
    NbStatus ns;
    const NbName *nm;
    char key[32], ad[140], who[64];
    int enumRc, i, rc;

    la->nbt = -1;
    la->n = lana_read(la->l, LANA_MAX, &enumRc);
    if (la->n == -1) {
        rec_addna(r, PG_BROWSING, "LANA", "NETAPI32.DLL has no Netbios");
        return;
    }
    if (la->n == -2) {
        rec_addf(r, PG_BROWSING, "LANA", "NCBENUM: 0x%02X %s", enumRc,
                 (LPSTR)lana_rc_text(enumRc));
        return;
    }
    if (la->n == 0)
        rec_add(r, PG_BROWSING, "LANA", "none (no NetBIOS transport)");
    for (i = 0; i < la->n; i++) {
        l = &la->l[i];
        s_fmt(key, sizeof(key), "LANA[%u]", l->num);
        if (l->rc != NRC_GOODRET && l->rc != NRC_INCOMP) {
            rec_addf(r, PG_BROWSING, key, "NCBASTAT: 0x%02X %s", l->rc,
                     (LPSTR)lana_rc_text(l->rc));
            continue;
        }
        lana_adapter(nd, l->st.mac, ad, sizeof(ad));
        rec_addf(r, PG_BROWSING, key, "%s, %s (rev %u.%u, type 0x%02X)",
                 (LPSTR)nb_transport_name(l->transport), (LPSTR)ad,
                 l->hdr.revMajor, l->hdr.revMinor, l->hdr.type);
        if (l->transport == NB_TR_NBT && la->nbt < 0)
            la->nbt = i;
        s_fmt(key, sizeof(key), "LANA[%u].Master", l->num);
        if (nd->workgroup[0] == 0)
            continue;
        if (lana_has_unique(&l->st, nd->workgroup, NB_SFX_LMB)) {
            rec_add(r, PG_BROWSING, key, "this computer");
            if (la->nbt == i)
                la->nbtSelf = 1;
            else if (la->other[0] == 0 && !lana_is_dialup(l->st.mac))
                s_fmt(la->other, sizeof(la->other), "%s: this computer",
                      (LPSTR)nb_transport_name(l->transport));
            continue;
        }
        if (l->transport == NB_TR_NBT) {
            rec_addna(r, PG_BROWSING, key, "see the Query rows");
            continue;
        }
        rc = lana_status(l->num, nd->workgroup, NB_SFX_LMB, LANA_WAIT_MS,
                         &h, &ns);
        if (rc != NRC_GOODRET) {
            rec_addf(r, PG_BROWSING, key, "%s<1D>: %s",
                     (LPSTR)nd->workgroup, (LPSTR)lana_rc_text(rc));
            continue;
        }
        nm = nb_find(&ns, NB_SFX_SERVER, 0);
        s_cpy(who, nm != NULL ? nm->name : "(no server name)", sizeof(who));
        rec_addf(r, PG_BROWSING, key, "%s, %02X-%02X-%02X-%02X-%02X-%02X",
                 (LPSTR)who, ns.mac[0], ns.mac[1], ns.mac[2], ns.mac[3],
                 ns.mac[4], ns.mac[5]);
        if (la->other[0] == 0)
            s_fmt(la->other, sizeof(la->other), "%s: %s",
                  (LPSTR)nb_transport_name(l->transport), (LPSTR)who);
    }
}

typedef struct {
    int    found;               /* master address known */
    int    self;                /* this computer is the master */
    int    statusOk;
    char   server[NB_NAME_LEN + 1];
    SmbProbe p;
} Steps;

void smb_probe(DWORD ip, const char *server, const char *calling, Record *r,
               int page, const char *prefix, SmbProbe *p)
{
    BYTE buf[1024];
    SmbNeg neg;
    char kSsn[48], kDialect[48], kSec[48];
    SOCKET s;
    int n;

    p->ssn = -1;
    p->neg = -1;
    s_fmt(kSsn, sizeof(kSsn), "%s.Session", (LPSTR)prefix);
    s_fmt(kDialect, sizeof(kDialect), "%s.SMB.Dialect", (LPSTR)prefix);
    s_fmt(kSec, sizeof(kSec), "%s.SMB.Security", (LPSTR)prefix);
    s = sk_connect(ip, NB_PORT_SSN, SSN_WAIT_MS, &p->connErr);
    if (s == INVALID_SOCKET) {
        rec_addf(r, page, kSsn, "tcp/139: %s",
                 (LPSTR)sk_error_text(p->connErr));
        return;
    }
    n = nbt_session_request(buf, sizeof(buf), server, NB_SFX_SERVER,
                            calling[0] ? calling : "NETDIAG");
    if (!sk_send_all(s, buf, n)) {
        p->ssn = NBT_BAD;
    } else {
        n = sk_recv_msg(s, buf, sizeof(buf), SSN_WAIT_MS);
        p->ssn = nbt_session_parse(buf, n, &p->ssnCode);
    }
    if (p->ssn == NBT_POSITIVE)
        rec_addf(r, page, kSsn, "%s<20>: accepted", (LPSTR)server);
    else if (p->ssn == NBT_NEGATIVE)
        rec_addf(r, page, kSsn, "%s<20>: refused, 0x%02X %s", (LPSTR)server,
                 p->ssnCode, (LPSTR)nbt_error_text(p->ssnCode));
    else
        rec_addf(r, page, kSsn, "%s<20>: no valid answer", (LPSTR)server);
    if (p->ssn == NBT_POSITIVE) {
        n = smb_negotiate(buf, sizeof(buf), (WORD)GetCurrentProcessId());
        if (sk_send_all(s, buf, n))
            n = sk_recv_msg(s, buf, sizeof(buf), SSN_WAIT_MS);
        else
            n = -1;
        p->neg = smb_parse_negotiate(buf, n > 0 ? n : 0, &neg);
        p->dialect = neg.dialect;
        p->negStatus = neg.status;
        switch (p->neg) {
        case SMB_NEG_OK:
            rec_add(r, page, kDialect, smb_dialect_name(neg.dialect));
            if (neg.hasSecMode)
                rec_addf(r, page, kSec, "%s, %s",
                         (LPSTR)(neg.secMode & 1 ? "user-level"
                                                 : "share-level"),
                         (LPSTR)(neg.secMode & 2 ? "encrypted passwords"
                                                 : "plain-text passwords"));
            break;
        case SMB_NEG_NONE:
            rec_add(r, page, kDialect,
                    "none of the Windows 9x dialects accepted (SMB1 off)");
            break;
        case SMB_NEG_SMB2:
            rec_add(r, page, kDialect, "answered with SMB2 only");
            break;
        case SMB_NEG_ERROR:
            rec_addf(r, page, kDialect, "error status 0x%08lX", neg.status);
            break;
        default:
            rec_add(r, page, kDialect, n == 0 ? "no answer"
                    : n < 0 ? "connection closed" : "not an SMB answer");
            break;
        }
    }
    sk_close(s);
}

static void own_steps(NetData *nd, Model *m, Steps *st, const Lanas *la)
{
    Record *r = &m->browse;
    DWORD t[NB_MAX_TARGETS], found[NB_MAX_ADDR], rtt;
    NbStatus ns;
    NbAstat h;
    char key[48], text[64];
    const NbName *nm;
    int nt, i, j, n, got = 0;

    st->p.ssn = -1;
    st->p.neg = -1;
    nt = nb_targets(nd, t);
    for (i = 0; i < nt && got == 0; i++) {
        ip_text(text, sizeof(text), t[i]);
        n = nb_query(t[i], 1, nd->workgroup, NB_SFX_LMB, found,
                     NB_MAX_ADDR);
        s_fmt(key, sizeof(key), "Query.%s<1D>.To", (LPSTR)nd->workgroup);
        rec_addf(r, PG_BROWSING, key, "%s: %s", (LPSTR)text,
                 (LPSTR)(n > 0 ? "answered" : n == 0 ? "no answer"
                                 : "send failed"));
        if (n > 0)
            got = n;
    }
    /* WINS knows the master browser too */
    for (i = 0; got == 0 && i < nd->nIf; i++) {
        for (j = 0; got == 0 && j < nd->ifs[i].nWins; j++) {
            n = nb_query(nd->ifs[i].wins[j], 0, nd->workgroup, NB_SFX_LMB,
                         found, NB_MAX_ADDR);
            ip_text(text, sizeof(text), nd->ifs[i].wins[j]);
            rec_addf(r, PG_BROWSING, "Query.WINS", "%s: %s", (LPSTR)text,
                     (LPSTR)(n > 0 ? "answered" : n == -2
                             ? "name not registered" : "no answer"));
            if (n > 0)
                got = n;
        }
    }
    /* Windows 9x does not see its own broadcast: the local name table of
     * the TCP/IP LANA tells whether this computer is the master */
    for (i = 0; got == 0 && la->nbtSelf && i < nd->nIf; i++) {
        if (!is_usable(nd->ifs[i].ip))
            continue;
        rec_addf(r, PG_BROWSING, "Query.Self.NameTable",
                 "LANA %u: %s<1D> registered", la->l[la->nbt].num,
                 (LPSTR)nd->workgroup);
        found[0] = nd->ifs[i].ip;
        got = 1;
        st->self = 1;
    }
    /* no LANA with the TCP/IP signature (no Netbios, or values not seen
     * on the VMs): ask the own node (Windows 98 answers it) */
    for (i = 0; got == 0 && la->nbt < 0 && i < nd->nIf; i++) {
        if (!is_usable(nd->ifs[i].ip))
            continue;
        ip_text(text, sizeof(text), nd->ifs[i].ip);
        if (!nb_status(nd->ifs[i].ip, &ns)) {
            rec_addf(r, PG_BROWSING, "Query.Self.NodeStatus", "%s: no answer",
                     (LPSTR)text);
            continue;
        }
        rec_addf(r, PG_BROWSING, "Query.Self.NodeStatus", "%s: %d names",
                 (LPSTR)text, ns.nNames);
        for (j = 0; j < ns.nNames; j++)
            if (ns.names[j].suffix == NB_SFX_LMB
                && s_eqi(ns.names[j].name, nd->workgroup)) {
                found[0] = nd->ifs[i].ip;
                got = 1;
                st->self = 1;
            }
    }
    for (i = 0; i < got; i++)
        add_ip_row(r, "Master.Address", found[i]);
    if (got == 0)
        return;
    st->found = 1;
    i = nb_pick(nd, found, got);
    if (got > 1)
        add_ip_row(r, "Master.Address.Used", found[i]);
    nd->master = found[i];
    if (is_own(nd, nd->master))
        st->self = 1;
    if (st->self)
        rec_add(r, PG_BROWSING, "Master.ThisComputer", "yes");

    st->statusOk = nb_status(nd->master, &ns);
    /* Windows 95 does not answer a node status to itself */
    if (!st->statusOk && st->self && la->nbt >= 0) {
        rec_addna(r, PG_BROWSING, "Master.NodeStatus",
                  "no answer; names from the local name table");
        ns = la->l[la->nbt].st;
        st->statusOk = 1;
    } else if (!st->statusOk && la->nbt >= 0
               && lana_status(la->l[la->nbt].num, nd->workgroup,
                              NB_SFX_LMB, LANA_WAIT_MS, &h, &ns)
                  == NRC_GOODRET) {
        /* Windows 95 sends the node status answer to udp/137, not to the
         * port of the request; VNBT asks from udp/137 */
        s_fmt(text, sizeof(text), "no answer to our port; names through "
              "LANA %u", la->l[la->nbt].num);
        rec_addna(r, PG_BROWSING, "Master.NodeStatus", text);
        st->statusOk = 1;
    } else if (!st->statusOk) {
        rec_addna(r, PG_BROWSING, "Master.NodeStatus", "no answer");
    }
    if (st->statusOk) {
        for (i = 0; i < ns.nNames; i++) {
            nb_name_text(text, sizeof(text), &ns.names[i]);
            rec_addf(r, PG_BROWSING, "Master.Name", "%s %s", (LPSTR)text,
                     (LPSTR)(ns.names[i].flags & 0x8000 ? "group" : "unique"));
        }
        /* Samba fills the unit ID of the node status with zeros. */
        if (ns.hasMac && (ns.mac[0] | ns.mac[1] | ns.mac[2] | ns.mac[3] |
                          ns.mac[4] | ns.mac[5]) == 0)
            rec_addna(r, PG_BROWSING, "Master.MAC", "not reported");
        else if (ns.hasMac)
            rec_addf(r, PG_BROWSING, "Master.MAC",
                     "%02X-%02X-%02X-%02X-%02X-%02X", ns.mac[0], ns.mac[1],
                     ns.mac[2], ns.mac[3], ns.mac[4], ns.mac[5]);
        nm = nb_find(&ns, NB_SFX_SERVER, 0);
        if (nm != NULL) {
            s_cpy(st->server, nm->name, sizeof(st->server));
            s_cpy(nd->masterName, nm->name, sizeof(nd->masterName));
        }
    }
    n = net_ping(nd->master, 1000, &rtt);
    rec_add(r, PG_BROWSING, "Master.Ping",
            n > 0 ? "answered" : n == 0 ? "no answer" : "n/a (no ICMP.DLL)");
    if (st->server[0] == 0) {
        rec_addna(r, PG_BROWSING, "Master.Session",
                  "no server name <20> to call");
        return;
    }
    smb_probe(nd->master, st->server, nd->computer, r, PG_BROWSING, "Master",
              &st->p);
}

static void browse_verdict(NetData *nd, Model *m, Node *c, const Lanas *la);

void browse_check(NetData *nd, Model *m, Node *c)
{
    Record *r = &m->browse;
    Lanas *la;

    rec_add(r, PG_BROWSING, "ComputerName",
            nd->computer[0] ? nd->computer : "(none)");
    rec_add(r, PG_BROWSING, "Workgroup",
            nd->workgroup[0] ? nd->workgroup : "(none)");
    la = (Lanas *)mem_alloc(sizeof(*la));
    if (la == NULL) {
        check_set(c, ST_ERROR, "Not checked: out of memory");
        return;
    }
    lana_rows(nd, r, la);
    browse_verdict(nd, m, c, la);
    mem_free(la);
}

static void browse_verdict(NetData *nd, Model *m, Node *c, const Lanas *la)
{
    Record *r = &m->browse;
    Steps st;
    WnetJob *job = NULL;
    int timeout = 0, i, wnetOk;
    char why[160];

    mem_zero(&st, sizeof(st));
    if (nd->workgroup[0] == 0 && !nd->is9x) {
        check_set(c, ST_INFO, "Not checked: no Windows 9x workgroup setting");
        return;
    }
    if (nd->workgroup[0] == 0) {
        check_set(c, ST_ERROR, "No workgroup set");
        rec_add(&c->rec, PG_CHECK, "Hint", "Set the workgroup in Control "
                "Panel > Network > Identification.");
        return;
    }
    if (!nd->winsockOk || !nd->udpOk) {
        check_set(c, ST_ERROR, "Not checked: TCP/IP is not working");
        rec_add(&c->rec, PG_CHECK, "Hint", "Fix the Protocols check first.");
        return;
    }
    own_steps(nd, m, &st, la);

    if (g_net.WNetOpenEnumA != NULL) {
        job = wnet_run(nd->workgroup, &timeout);
        if (job == NULL) {
            rec_add(r, PG_BROWSING, "BrowseList.Result", timeout
                    ? "no result within 30 s" : "could not start");
        } else {
            if (job->provider[0])
                rec_add(r, PG_BROWSING, "BrowseList.Provider",
                        job->provider);
            for (i = 0; i < job->nGroups; i++)
                rec_add(r, PG_BROWSING, "BrowseList.Workgroup",
                        job->groups[i]);
            if (job->error != NO_ERROR)
                rec_addf(r, PG_BROWSING, "BrowseList.Result",
                         "%s: %lu %s%s%s", (LPSTR)job->step, job->error,
                         (LPSTR)wnet_error_text(job->error),
                         (LPSTR)(job->extError[0] ? ": " : ""),
                         (LPSTR)job->extError);
            else
                rec_addf(r, PG_BROWSING, "BrowseList.Result",
                         "%d servers in %s", job->nServers,
                         (LPSTR)nd->workgroup);
            for (i = 0; i < job->nServers; i++)
                rec_add(r, PG_BROWSING, "BrowseList.Server",
                        job->servers[i]);
        }
    } else {
        rec_addna(r, PG_BROWSING, "BrowseList.Result",
                  "MPR.DLL has no WNetOpenEnumA");
    }
    rec_append(&c->rec, r);
    wnetOk = job != NULL && job->error == NO_ERROR && job->nServers > 0;
    if (job != NULL && job->error == NO_ERROR) {
        nd->browseRead = 1;
        for (i = 0; i < job->nServers && i < ND_MAX_STATION; i++)
            s_cpy(nd->station[i], job->servers[i], ND_STATION_LEN);
        nd->nStation = i;
    }

    /* the verdict */
    if (!st.found) {
        check_set(c, wnetOk ? ST_WARN : ST_ERROR,
                  "No master browser answered for %s<1D>",
                  (LPSTR)nd->workgroup);
        rec_addf(&c->rec, PG_CHECK, "Hint", "No computer in this subnet "
                 "is the master browser of workgroup %s on TCP/IP. Check "
                 "that the workgroup name is the same as on the other "
                 "computers, that one of them has File and Printer Sharing "
                 "(or Samba with 'local master = yes'), and wait up to 15 "
                 "minutes after it starts.", (LPSTR)nd->workgroup);
        if (la->other[0])
            rec_addf(&c->rec, PG_CHECK, "Hint", "Another transport has a "
                     "master browser (%s), so Network Neighborhood can "
                     "list computers through it; computers with TCP/IP "
                     "only do not see that list.", (LPSTR)la->other);
    } else if (st.self) {
        check_set(c, wnetOk ? ST_OK : ST_WARN,
                  "This computer is the master browser of %s",
                  (LPSTR)nd->workgroup);
        rec_add(&c->rec, PG_CHECK, "Hint", "No other master browser "
                "answered first. If another computer (a NAS or Samba "
                "server) should be the master, it is not reachable or not "
                "in this workgroup.");
    } else if (st.p.ssn != NBT_POSITIVE) {
        if (st.p.ssn == -1 && st.server[0] == 0)
            s_cpy(why, "its node status gave no server name", sizeof(why));
        else if (st.p.ssn == -1)
            s_fmt(why, sizeof(why), "tcp/139: %s",
                  (LPSTR)sk_error_text(st.p.connErr));
        else if (st.p.ssn == NBT_NEGATIVE)
            s_fmt(why, sizeof(why), "session refused: %s",
                  (LPSTR)nbt_error_text(st.p.ssnCode));
        else
            s_cpy(why, "no valid session answer", sizeof(why));
        check_set(c, ST_ERROR, "Master %s: %s",
                  (LPSTR)(st.server[0] ? st.server : "browser"), (LPSTR)why);
        rec_add(&c->rec, PG_CHECK, "Hint", "Windows 9x reaches the master "
                "browser only through the NetBIOS session service on "
                "tcp/139. Check the firewall of the master and that it "
                "offers NetBIOS over TCP/IP (Samba: 'disable netbios = "
                "no', 'smb ports = 445 139').");
    } else if (st.p.neg != SMB_NEG_OK) {
        check_set(c, ST_ERROR, "Master %s does not accept SMB1",
                  (LPSTR)st.server);
        rec_add(&c->rec, PG_CHECK, "Hint", "The master browser offers none "
                "of the SMB1 dialects of Windows 9x, so Windows cannot get "
                "the browse list from it. On a Samba master set 'server min "
                "protocol = NT1' (and 'lanman auth = yes' for share "
                "passwords), or make a computer with SMB1 the master "
                "browser ('local master = no' / 'preferred master').");
    } else if (job == NULL || !wnetOk) {
        check_set(c, job == NULL && !timeout ? ST_OK : ST_WARN,
                  "Master %s answers; %s", (LPSTR)st.server,
                  (LPSTR)(timeout ? "browse list timed out"
                          : job == NULL ? "browse list not checked"
                          : job->error != NO_ERROR ? "Windows got no browse list"
                          : "browse list is empty"));
        rec_add(&c->rec, PG_CHECK, "Hint", "The master browser speaks SMB1, "
                "but Windows has no browse list yet. Right after start or "
                "after the master changed, the list takes up to 15 minutes. "
                "Check that Client for Microsoft Networks is bound to TCP/IP "
                "and that the workgroup is spelled the same everywhere.");
    } else {
        check_set(c, ST_OK, "%s (%s), %d servers", (LPSTR)st.server,
                  (LPSTR)smb_dialect_name(st.p.dialect), job->nServers);
    }
    if (job != NULL)
        mem_free(job);
}

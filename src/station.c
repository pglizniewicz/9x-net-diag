/*
 * The Computers page: whether this computer reaches each computer of the
 * browse list of its workgroup. See station.h.
 *
 * Per computer NAME, read-only steps (no connection to a share, nothing
 * that asks for a password):
 *  - TCP/IP: a broadcast name query for NAME<20> to the subnets of this
 *    computer, then WINS; on an answer an echo request, a NetBIOS
 *    session to NAME<20> on tcp/139 and the SMB1 NEGOTIATE of Windows
 *    9x (smb_probe), which is what the redirector does before it lists
 *    the shares. A name query, not a node status: Windows 95 answers a
 *    node status to udp/137 instead of the port that asked (browse.c).
 *  - NetBEUI and NetBIOS over IPX/SPX: an NCBASTAT of NAME<20> on the
 *    LANA of each such transport, the Dial-Up Adapter left out. It tells
 *    that the computer answers on that transport, not that a session
 *    would be accepted: NCBCALL needs a name of our own (NCBADDNAME).
 *    File sharing over IPX/SPX without NetBIOS (direct hosting) is not
 *    asked, so a silent IPX LANA does not prove that there is no IPX.
 *  - Shares: when a protocol is common, WNetOpenEnum on \\NAME in a
 *    thread of its own, the way Network Neighborhood lists the shares.
 *    The redirector logs on to the computer for it with the Windows
 *    logon of this computer (no dialog: WNetOpenEnum shows none); no
 *    share is connected. Because that sends the user name and a response
 *    made from the password to every computer of the list, the step runs
 *    only after a yes: the remembered answer (settings.h) or the
 *    question of the UI (CollectAsk). /report does not read the
 *    remembered answer: it lists the shares only with /shares. Windows 98 SE on the LAN cannot list the shares
 *    of a Windows 10 computer whose named shares it opens (VERIFY.md
 *    item 26).
 * Each transport then gets a Protocol.* row that compares the two sides:
 * the other computer's answer and, from the registry, whether Client for
 * Microsoft Networks is bound to that protocol on a network card here.
 * The word before the first colon of the row is the column text of the
 * page: yes, no, no? (IPX), unbound, error, none, n/a.
 * This computer is not asked: Windows 9x does not answer its own
 * broadcast; its rows show its own bindings.
 */
#include "station.h"
#include "browse.h"
#include "netapi.h"
#include "lana.h"
#include "netreg.h"
#include "settings.h"

#define ST_BUDGET_MS    120000UL    /* all computers together */
/* longer than the 3 s after which NetBIOS over IPX/SPX itself reports
 * no answer (VERIFY.md item 21), so a computer that is off ends with
 * that code rather than with NCBCANCEL */
#define ST_LANA_MS      4000
#define ST_PING_MS      1000
#define ST_SHARE_MS     20000UL     /* WNetOpenEnum of one computer */
#define ST_SHARE_MAX    16          /* share names kept for the report */
#define ST_NAME_LEN     64

typedef struct {
    LanaInfo l[LANA_MAX];
    int      n;
} Lanas;

/* The transports of the Protocol.* rows and the columns of the page. */
enum { TR_TCP, TR_NETBEUI, TR_IPX, TR_N };

const char *const g_stationCol[STATION_NCOL] = {
    "TCP/IP", "NetBEUI", "IPX"
};
const char *const g_stationKey[STATION_NCOL] = {
    "Protocol.TCPIP", "Protocol.NetBEUI", "Protocol.IPX"
};
static const char *const s_trComp[TR_N] = { "MSTCP", "NETBEUI", "NWLINK" };

/* This computer's side of a transport (the registry, not the LANAs). */
#define HERE_NONE       0   /* not bound to a working network card */
#define HERE_UNBOUND    1   /* on the card, Client not bound to it */
#define HERE_BOUND      2   /* Client for Microsoft Networks bound */
#define HERE_UNKNOWN    3   /* not Windows 9x: bindings not read */

/* The other computer's side. */
#define THERE_NOTRUN    0   /* not asked: no LANA or no TCP/IP here */
#define THERE_SILENT    1
#define THERE_ANSWER    2

typedef struct {
    int      here[TR_N];
    DWORD    ip;            /* 0 = name not found on TCP/IP */
    int      pinged;        /* 1 answered, 0 no answer, -1 n/a */
    SmbProbe p;
    int      there[TR_N];
    int      shares;        /* SH_* */
    DWORD    shareErr;      /* SH_ERROR: the code */
    char     shareText[96]; /* SH_ERROR: the provider's text, or "" */
} Probe;

/* Whether this run lists shares: decided before the first share list. */
typedef struct {
    Record    *browse;      /* gets the row Shares.Listing */
    int        mode;        /* COLLECT_SHARES_* */
    CollectAsk ask;
    void      *ctx;
    int        decided;
    int        list;
    DWORD      waited;      /* ms in ask: not part of ST_BUDGET_MS */
} ShareGate;

/* The share list step. */
#define SH_NOTRUN       0
#define SH_OK           1
#define SH_ERROR        2
#define SH_TIMEOUT      3

static int comp_binds(const NetData *nd, const char *id, const char *what)
{
    int k = nd_comp(nd, id), i;

    if (k < 0)
        return 0;
    for (i = 0; i < nd->comp[k].nBind; i++)
        if (nd_is(nd->comp[k].bind[i], what))
            return 1;
    return 0;
}

/* Client for Microsoft Networks is bound to this protocol instance; for
 * IPX/SPX also through NetBIOS over IPX/SPX (NWNBLINK). */
static int client_bound(const NetData *nd, const char *id)
{
    int k = nd_comp(nd, id), i;

    if (comp_binds(nd, id, "VREDIR"))
        return 1;
    if (k < 0)
        return 0;
    for (i = 0; i < nd->comp[k].nBind; i++)
        if (nd_is(nd->comp[k].bind[i], "NWNBLINK")
            && comp_binds(nd, nd->comp[k].bind[i], "VREDIR"))
            return 1;
    return 0;
}

/* The transport on the working network cards of this computer. */
static int here_state(const NetData *nd, int t)
{
    const NdAdapter *a;
    int i, j, best = HERE_NONE;

    if (!nd->is9x)
        return HERE_UNKNOWN;
    for (i = 0; i < nd->nAd; i++) {
        a = &nd->ad[i];
        if (a->isVirtual || !nr_adapter_ok(nd, a))
            continue;
        for (j = 0; j < a->nBind; j++) {
            if (!nd_is(a->bind[j], s_trComp[t]))
                continue;
            if (client_bound(nd, a->bind[j]))
                return HERE_BOUND;
            best = HERE_UNBOUND;
        }
    }
    return best;
}

/* Name query for name<20>: the subnet broadcasts, then WINS. Returns the
 * number of addresses in found, 0 when the name does not answer. */
static int tcp_find(const NetData *nd, const char *name, Record *r,
                    DWORD *found)
{
    DWORD t[NB_MAX_TARGETS];
    char text[20];
    int nt, i, j, n;

    nt = nb_targets(nd, t);
    /* the subnet broadcasts reach the same computers as the limited
     * broadcast; it is asked only when there is no subnet */
    if (nt > 1)
        nt--;
    for (i = 0; i < nt; i++) {
        ip_text(text, sizeof(text), t[i]);
        n = nb_query(t[i], 1, name, NB_SFX_SERVER, found, NB_MAX_ADDR);
        rec_addf(r, PG_CHECK, "TCPIP.Query", "%s: %s", (LPSTR)text,
                 (LPSTR)(n > 0 ? "answered" : n == 0 ? "no answer"
                                 : "send failed"));
        if (n > 0)
            return n;
    }
    for (i = 0; i < nd->nIf; i++)
        for (j = 0; j < nd->ifs[i].nWins; j++) {
            ip_text(text, sizeof(text), nd->ifs[i].wins[j]);
            n = nb_query(nd->ifs[i].wins[j], 0, name, NB_SFX_SERVER, found,
                         NB_MAX_ADDR);
            rec_addf(r, PG_CHECK, "TCPIP.WINS", "%s: %s", (LPSTR)text,
                     (LPSTR)(n > 0 ? "answered" : n == -2
                             ? "name not registered" : "no answer"));
            if (n > 0)
                return n;
        }
    return 0;
}

static void tcp_steps(const NetData *nd, const char *name, Record *r,
                      Probe *pr)
{
    DWORD found[NB_MAX_ADDR], rtt;
    char text[20];
    int n, nf, i;

    pr->p.ssn = -1;
    pr->p.neg = -1;
    pr->pinged = -1;
    if (!nd->winsockOk || !nd->udpOk) {
        rec_addna(r, PG_CHECK, "TCPIP", "TCP/IP is not working here");
        return;
    }
    nf = tcp_find(nd, name, r, found);
    pr->ip = nf > 0 ? found[nb_pick(nd, found, nf)] : 0;
    pr->there[TR_TCP] = pr->ip != 0 ? THERE_ANSWER : THERE_SILENT;
    if (pr->ip == 0)
        return;
    ip_text(text, sizeof(text), pr->ip);
    rec_add(r, PG_CHECK, "TCPIP.Address", text);
    /* a computer with two cards answers with the addresses of both */
    for (i = 0; i < nf; i++)
        if (found[i] != pr->ip) {
            ip_text(text, sizeof(text), found[i]);
            rec_addf(r, PG_CHECK, "TCPIP.Address.Other", "%s (not used)",
                     (LPSTR)text);
        }
    if (nf > 1)
        rec_addf(r, PG_CHECK, "TCPIP.Address.Note", "The name answers with "
                 "%d addresses; NetDiag uses the first one in a subnet of "
                 "this computer, otherwise the first one.", nf);
    n = net_ping(pr->ip, ST_PING_MS, &rtt);
    pr->pinged = n > 0 ? 1 : n == 0 ? 0 : -1;
    rec_add(r, PG_CHECK, "TCPIP.Ping", n > 0 ? "answered" : n == 0
            ? "no answer" : "n/a (no ICMP.DLL)");
    smb_probe(pr->ip, name, nd->computer, r, PG_CHECK, "TCPIP", &pr->p);
}

/* --- the shares: WNetOpenEnum on \\NAME in a thread of its own --- */

typedef struct {
    char  server[ST_NAME_LEN + 2];      /* "\\NAME" */
    char  provider[ST_NAME_LEN];        /* "" = not known */
    DWORD error;
    char  step[24];
    char  extError[256];
    char  names[ST_SHARE_MAX][ST_NAME_LEN];
    int   nNames;
    int   nShares;
    LONG  abandoned;    /* the waiting side gave up: the thread frees it */
} ShareJob;

#define SHARE_BUF   16384

static DWORD WINAPI share_thread(LPVOID arg)
{
    ShareJob *job = (ShareJob *)arg;
    NETRESOURCEA nr, *e;
    HANDLE h;
    BYTE *buf;
    DWORD r, count, size, i, ext = 0;
    char prov[ST_NAME_LEN];
    const char *nm;

    /* on the heap: the code is built without stack probes (browse.c) */
    buf = (BYTE *)mem_alloc(SHARE_BUF);
    if (buf == NULL) {
        job->error = ERROR_NOT_ENOUGH_MEMORY;
        s_cpy(job->step, "out of memory", sizeof(job->step));
        goto out;
    }
    mem_zero(&nr, sizeof(nr));
    nr.dwScope = RESOURCE_GLOBALNET;
    nr.dwType = RESOURCETYPE_ANY;
    nr.dwDisplayType = RESOURCEDISPLAYTYPE_SERVER;
    nr.dwUsage = RESOURCEUSAGE_CONTAINER;
    nr.lpRemoteName = job->server;
    nr.lpProvider = job->provider[0] ? job->provider : NULL;
    r = g_net.WNetOpenEnumA(RESOURCE_GLOBALNET, RESOURCETYPE_ANY, 0, &nr,
                            &h);
    if (r != NO_ERROR) {
        s_cpy(job->step, "WNetOpenEnum", sizeof(job->step));
    } else {
        for (;;) {
            count = 0xFFFFFFFF;
            size = SHARE_BUF;
            r = g_net.WNetEnumResourceA(h, &count, buf, &size);
            if (r == ERROR_NO_MORE_ITEMS) {
                r = NO_ERROR;
                break;
            }
            if (r != NO_ERROR) {
                s_cpy(job->step, "WNetEnumResource", sizeof(job->step));
                break;
            }
            for (i = 0; i < count; i++) {
                e = &((NETRESOURCEA *)buf)[i];
                job->nShares++;
                if (job->nNames >= ST_SHARE_MAX)
                    continue;
                /* "\\NAME\SHARE": the part after the last backslash */
                nm = e->lpRemoteName != NULL ? e->lpRemoteName : "";
                while (s_findi(nm, "\\") != NULL)
                    nm = s_findi(nm, "\\") + 1;
                s_cpy(job->names[job->nNames++], nm, ST_NAME_LEN);
            }
        }
        g_net.WNetCloseEnum(h);
    }
    job->error = r;
    if (r == ERROR_EXTENDED_ERROR && g_net.WNetGetLastErrorA != NULL)
        g_net.WNetGetLastErrorA(&ext, job->extError, sizeof(job->extError),
                                prov, sizeof(prov));
    s_trim(job->extError);
    mem_free(buf);
out:
    if (InterlockedExchange(&job->abandoned, 1) == 1)
        mem_free(job);
    return 0;
}

static int gate_open(ShareGate *g)
{
    DWORD t0;
    int v;

    if (g->decided)
        return g->list;
    g->decided = 1;
    if (g->mode != COLLECT_SHARES_UI) {
        g->list = g->mode == COLLECT_SHARES_YES;
        rec_add(g->browse, PG_BROWSING, "Shares.Listing", g->list
                ? "yes: /report /shares" : "no: /report without /shares");
        return g->list;
    }
    v = set_shares();
    if (v != SET_ASK) {
        g->list = v;
        rec_addf(g->browse, PG_BROWSING, "Shares.Listing", "%s: remembered "
                 "answer (%s, %s)", (LPSTR)(v ? "yes" : "no"),
                 (LPSTR)SET_KEY_TEXT, (LPSTR)SET_SHARES);
    } else if (g->ask != NULL) {
        t0 = GetTickCount();
        g->list = g->ask(g->ctx, COLLECT_ASK_SHARES) ? 1 : 0;
        g->waited = GetTickCount() - t0;
        rec_addf(g->browse, PG_BROWSING, "Shares.Listing", "%s: answered "
                 "in this run%s", (LPSTR)(g->list ? "yes" : "no"),
                 (LPSTR)(set_shares() != SET_ASK ? ", remembered" : ""));
    } else {
        g->list = 0;
        rec_add(g->browse, PG_BROWSING, "Shares.Listing", "no: no "
                "remembered answer and nobody to ask");
    }
    return g->list;
}

/* Lists the shares of name; adds the Shares rows. */
static void share_steps(const char *name, const char *provider, Record *r,
                        Probe *pr)
{
    ShareJob *job;
    HANDLE th;
    DWORD tid;
    int i;

    if (g_net.WNetOpenEnumA == NULL) {
        rec_addna(r, PG_CHECK, "Shares", "MPR.DLL has no WNetOpenEnumA");
        return;
    }
    job = (ShareJob *)mem_alloc(sizeof(ShareJob));
    if (job == NULL) {
        rec_addna(r, PG_CHECK, "Shares", "out of memory");
        return;
    }
    s_cpy(job->server, "\\\\", sizeof(job->server));
    s_cat(job->server, name, sizeof(job->server));
    s_cpy(job->provider, provider != NULL ? provider : "",
          sizeof(job->provider));
    th = CreateThread(NULL, SI_THREAD_STACK, share_thread, job, 0, &tid);
    if (th == NULL) {
        mem_free(job);
        rec_addna(r, PG_CHECK, "Shares", "could not start a thread");
        return;
    }
    if (WaitForSingleObject(th, ST_SHARE_MS) != WAIT_OBJECT_0) {
        CloseHandle(th);
        pr->shares = SH_TIMEOUT;
        rec_addf(r, PG_CHECK, "Shares", "no result within %lu s",
                 ST_SHARE_MS / 1000);
        if (InterlockedExchange(&job->abandoned, 1) == 1)
            mem_free(job);      /* it ended just now */
        return;
    }
    CloseHandle(th);
    if (job->error != NO_ERROR) {
        pr->shares = SH_ERROR;
        pr->shareErr = job->error;
        s_cpy(pr->shareText, job->extError, sizeof(pr->shareText));
        rec_addf(r, PG_CHECK, "Shares", "%s %s: %lu %s%s%s",
                 (LPSTR)job->server, (LPSTR)job->step, job->error,
                 (LPSTR)wnet_error_text(job->error),
                 (LPSTR)(job->extError[0] ? ": " : ""),
                 (LPSTR)job->extError);
    } else {
        pr->shares = SH_OK;
        rec_addf(r, PG_CHECK, "Shares", "%d listed", job->nShares);
        for (i = 0; i < job->nNames; i++)
            rec_add(r, PG_CHECK, "Share", job->names[i]);
    }
    mem_free(job);
}

static int tr_index(int transport)
{
    return transport == NB_TR_NETBEUI ? TR_NETBEUI
         : transport == NB_TR_IPX ? TR_IPX : -1;
}

static const char *tr_key(int transport)
{
    return transport == NB_TR_NETBEUI ? "NetBEUI"
         : transport == NB_TR_IPX ? "IPX" : "LANA";
}

/* NCBASTAT of name<20> on each LANA that is not TCP/IP or Dial-Up. */
static void lana_steps(const Lanas *la, const char *name, Record *r,
                       Probe *pr)
{
    const LanaInfo *l;
    NbAstat h;
    NbStatus ns;
    int i, rc, t;

    for (i = 0; i < la->n; i++) {
        l = &la->l[i];
        if ((l->rc != NRC_GOODRET && l->rc != NRC_INCOMP)
            || l->transport == NB_TR_NBT || lana_is_dialup(l->st.mac))
            continue;
        t = tr_index(l->transport);
        rc = lana_status(l->num, name, NB_SFX_SERVER, ST_LANA_MS, &h, &ns);
        if (rc != NRC_GOODRET) {
            rec_addf(r, PG_CHECK, tr_key(l->transport), "LANA %u: %s",
                     l->num, (LPSTR)lana_rc_text(rc));
            if (t >= 0 && pr->there[t] == THERE_NOTRUN)
                pr->there[t] = THERE_SILENT;
            continue;
        }
        rec_addf(r, PG_CHECK, tr_key(l->transport), "LANA %u: answered, "
                 "adapter %02X-%02X-%02X-%02X-%02X-%02X", l->num, ns.mac[0],
                 ns.mac[1], ns.mac[2], ns.mac[3], ns.mac[4], ns.mac[5]);
        if (t >= 0)
            pr->there[t] = THERE_ANSWER;
    }
}

static int tcp_ok(const Probe *pr)
{
    return pr->p.ssn == NBT_POSITIVE && pr->p.neg == SMB_NEG_OK;
}

static int bound_here(const Probe *pr, int t)
{
    return pr->here[t] == HERE_BOUND || pr->here[t] == HERE_UNKNOWN;
}

/* Both computers can use transport t: the name answers there and the
 * Client is bound to it here (or the bindings are not known). */
static int common(const Probe *pr, int t)
{
    return pr->there[t] == THERE_ANSWER
        && bound_here(pr, t) && (t != TR_TCP || tcp_ok(pr));
}

/* The Protocol.* row of transport t. The word before the colon is what
 * the column of the Computers page shows. */
static void match_row(Record *r, const Probe *pr, int t)
{
    const char *k = g_stationKey[t];
    const char *n = g_stationCol[t];

    if (pr->here[t] == HERE_NONE && pr->there[t] == THERE_ANSWER) {
        rec_addf(r, PG_CHECK, k, "unbound: it answers on %s, but %s is not "
                 "bound to the network card here", (LPSTR)n, (LPSTR)n);
    } else if (pr->here[t] == HERE_NONE) {
        rec_addf(r, PG_CHECK, k, "none: %s is not on the network card of "
                 "this computer, so the other computer's %s is not known",
                 (LPSTR)n, (LPSTR)n);
    } else if (pr->there[t] == THERE_NOTRUN) {
        rec_addf(r, PG_CHECK, k, "n/a: not asked (%s)", (LPSTR)(t == TR_TCP
                 ? "TCP/IP is not working here" : t == TR_IPX
                 ? "no NetBIOS over IPX/SPX here" : "no NetBEUI LANA here"));
    } else if (pr->there[t] == THERE_SILENT) {
        if (t == TR_IPX)
            rec_add(r, PG_CHECK, k, "no?: no answer through NetBIOS over "
                    "IPX/SPX; file sharing over IPX/SPX without NetBIOS is "
                    "not checked");
        else
            rec_addf(r, PG_CHECK, k, "no: the name does not answer on %s",
                     (LPSTR)n);
    } else if (pr->here[t] == HERE_UNBOUND) {
        rec_addf(r, PG_CHECK, k, "unbound: it answers on %s, but Client "
                 "for Microsoft Networks is not bound to %s here",
                 (LPSTR)n, (LPSTR)n);
    } else if (t == TR_TCP && !tcp_ok(pr)) {
        rec_add(r, PG_CHECK, k, "error: the name answers, the file sharing "
                "session does not (see TCPIP.Session)");
    } else {
        rec_addf(r, PG_CHECK, k, "yes: both computers use %s%s", (LPSTR)n,
                 (LPSTR)(pr->here[t] == HERE_UNKNOWN
                         ? " (bindings of this computer not read)" : ""));
    }
}

/* "NetBEUI, IPX": the names of the transports where f(pr, t) holds. */
static void tr_list(char *dst, int cap, const Probe *pr,
                    int (*f)(const Probe *, int))
{
    int t;

    dst[0] = 0;
    for (t = 0; t < TR_N; t++)
        if (f(pr, t)) {
            if (dst[0])
                s_cat(dst, ", ", cap);
            s_cat(dst, g_stationCol[t], cap);
        }
}

static int asked(const Probe *pr, int t)
{
    return pr->there[t] != THERE_NOTRUN && pr->here[t] != HERE_NONE;
}

static int missing_here(const Probe *pr, int t)
{
    return pr->here[t] == HERE_NONE;
}

static int unbound_here(const Probe *pr, int t)
{
    return !bound_here(pr, t) && pr->there[t] == THERE_ANSWER;
}

/* Why the TCP/IP steps did not end with a common transport. */
static void tcp_why(const Probe *pr, char *dst, int cap)
{
    char ip[20];

    ip_text(ip, sizeof(ip), pr->ip);
    if (pr->here[TR_TCP] == HERE_NONE)
        s_cpy(dst, "not on the network card here", cap);
    else if (pr->there[TR_TCP] == THERE_NOTRUN)
        s_cpy(dst, "not working here", cap);
    else if (pr->ip == 0)
        s_cpy(dst, "name not found", cap);
    else if (pr->p.ssn == -1)
        s_fmt(dst, cap, "%s, tcp/139: %s", (LPSTR)ip,
              (LPSTR)sk_error_text(pr->p.connErr));
    else if (pr->p.ssn == NBT_NEGATIVE)
        s_fmt(dst, cap, "%s, session refused: %s", (LPSTR)ip,
              (LPSTR)nbt_error_text(pr->p.ssnCode));
    else if (pr->p.ssn != NBT_POSITIVE)
        s_fmt(dst, cap, "%s, no valid session answer", (LPSTR)ip);
    else if (pr->p.neg != SMB_NEG_OK)
        s_fmt(dst, cap, "%s, no SMB1 dialect accepted", (LPSTR)ip);
    else
        s_fmt(dst, cap, "%s, Client not bound to TCP/IP here", (LPSTR)ip);
}

static const char *const s_bindHint =
    "Control Panel > Network > (protocol) -> (network card) > Properties > "
    "Bindings: check Client for Microsoft Networks.";

static int any_common(const Probe *pr)
{
    int t;

    for (t = 0; t < TR_N; t++)
        if (common(pr, t))
            return 1;
    return 0;
}

/* The share list failed: "share list: 66" for the result text. */
static void share_why(const Probe *pr, char *dst, int cap)
{
    if (pr->shares == SH_TIMEOUT)
        s_fmt(dst, cap, "share list: no result within %lu s",
              ST_SHARE_MS / 1000);
    else if (pr->shareText[0])
        s_fmt(dst, cap, "share list: %s", (LPSTR)pr->shareText);
    else
        s_fmt(dst, cap, "share list: error %lu", pr->shareErr);
}

static void share_hint(Node *c, const Probe *pr)
{
    DWORD e = pr->shareErr;

    if (pr->shares == SH_ERROR && (e == ERROR_ACCESS_DENIED || e == 86
                                   || e == 1326))
        rec_add(&c->rec, PG_CHECK, "Hint", "The computer does not accept "
                "the Windows logon of this computer (user name and "
                "password) for the share list. Check that it has a user "
                "account with this name and password.");
    else
        rec_addf(&c->rec, PG_CHECK, "Hint", "The file sharing session "
                 "works, but Windows cannot list the shares of %s, so "
                 "Network Neighborhood cannot open it. A share opens by its "
                 "full name: Start > Run > \\\\%s\\share, or Map "
                 "Network Drive.", (LPSTR)c->name, (LPSTR)c->name);
}

static void verdict(Node *c, const Probe *pr)
{
    char why[120], ip[20], list[48], more[48], sh[112];

    ip_text(ip, sizeof(ip), pr->ip);
    tcp_why(pr, why, sizeof(why));
    tr_list(list, sizeof(list), pr, common);
    sh[0] = 0;
    if (pr->shares == SH_ERROR || pr->shares == SH_TIMEOUT) {
        s_cpy(sh, "; ", sizeof(sh));
        share_why(pr, sh + 2, sizeof(sh) - 2);
    }
    if (common(pr, TR_TCP)) {
        check_set(c, sh[0] ? ST_WARN : ST_OK, "%s, %s%s", (LPSTR)ip,
                  (LPSTR)smb_dialect_name(pr->p.dialect), (LPSTR)sh);
        if (sh[0])
            share_hint(c, pr);
        return;
    }
    if (list[0]) {
        check_set(c, ST_WARN, "%s only; TCP/IP: %s%s", (LPSTR)list,
                  (LPSTR)why, (LPSTR)sh);
        if (sh[0])
            share_hint(c, pr);
        if (unbound_here(pr, TR_TCP))
            rec_addf(&c->rec, PG_CHECK, "Hint", "It answers on TCP/IP, "
                     "but this computer's Client does not use TCP/IP. %s",
                     (LPSTR)s_bindHint);
        else
            rec_add(&c->rec, PG_CHECK, "Hint", "Network Neighborhood can "
                    "connect to it through the common protocol. Computers "
                    "with TCP/IP only cannot. Check that File and Printer "
                    "Sharing is bound to TCP/IP on it (Network > TCP/IP > "
                    "Properties > Bindings).");
        return;
    }
    if (pr->ip != 0 && bound_here(pr, TR_TCP)) {
        check_set(c, ST_ERROR, "%s", (LPSTR)why);
        if (pr->p.ssn == -1)
            rec_add(&c->rec, PG_CHECK, "Hint", "The name answers, but "
                    "tcp/139 does not. A firewall on the computer blocks it, "
                    "or it has no NetBIOS session service (Samba: 'smb ports "
                    "= 445 139', Windows: NetBIOS over TCP/IP turned off).");
        else if (pr->p.ssn == NBT_NEGATIVE)
            rec_add(&c->rec, PG_CHECK, "Hint", "The computer refuses a "
                    "session to its name <20>: no file sharing service runs "
                    "there, or it is out of sessions.");
        else
            rec_add(&c->rec, PG_CHECK, "Hint", "The computer accepts the "
                    "session but none of the SMB1 dialects of Windows 9x. "
                    "On Samba set 'server min protocol = NT1'; on Windows 10 "
                    "and later turn on SMB 1.0/CIFS file sharing support.");
        return;
    }
    tr_list(list, sizeof(list), pr, unbound_here);
    if (list[0]) {
        check_set(c, ST_ERROR, "No common protocol: it answers on %s, "
                  "which Client for Microsoft Networks here does not use", (LPSTR)list);
        rec_addf(&c->rec, PG_CHECK, "Hint", "Bind Client for Microsoft "
                 "Networks to %s on this computer: %s", (LPSTR)list,
                 (LPSTR)s_bindHint);
        return;
    }
    tr_list(list, sizeof(list), pr, asked);
    tr_list(more, sizeof(more), pr, missing_here);
    if (list[0] == 0) {
        check_set(c, ST_ERROR, "Not checked: no usable protocol here");
        return;
    }
    check_set(c, ST_ERROR, "No answer on %s", (LPSTR)list);
    rec_addf(&c->rec, PG_CHECK, "Hint", "The computer is turned off, left "
             "the network or has another name now. The master browser "
             "keeps a computer in the list for up to about 45 minutes after "
             "its last announcement.%s%s%s", (LPSTR)(more[0]
             ? " Or it shares only through a protocol this computer does "
               "not have: " : ""), (LPSTR)more, (LPSTR)(more[0] ? "." : ""));
}

static void one(const NetData *nd, const Lanas *la, const char *provider,
                ShareGate *gate, Node *c)
{
    Probe pr;
    int t;

    mem_zero(&pr, sizeof(pr));
    for (t = 0; t < TR_N; t++)
        pr.here[t] = here_state(nd, t);
    if (nd->computer[0] && s_eqi(c->name, nd->computer)) {
        rec_add(&c->rec, PG_CHECK, "Computer", "this computer");
        for (t = 0; t < TR_N; t++)
            rec_addf(&c->rec, PG_CHECK, g_stationKey[t], "%s",
                     (LPSTR)(pr.here[t] == HERE_BOUND ? "yes: this computer"
                     : pr.here[t] == HERE_UNBOUND ? "unbound: Client for "
                       "Microsoft Networks is not bound to it"
                     : pr.here[t] == HERE_NONE ? "none: not on the network "
                       "card" : "n/a: bindings not read"));
        check_set(c, ST_OK, "This computer");
        return;
    }
    tcp_steps(nd, c->name, &c->rec, &pr);
    lana_steps(la, c->name, &c->rec, &pr);
    for (t = 0; t < TR_N; t++)
        match_row(&c->rec, &pr, t);
    if (any_common(&pr)) {
        if (gate_open(gate))
            share_steps(c->name, provider, &c->rec, &pr);
        else
            rec_addna(&c->rec, PG_CHECK, "Shares", "not listed, see "
                      "Shares.Listing on the Browsing page");
    }
    verdict(c, &pr);
}

void station_run(const NetData *nd, Model *m, int shares, CollectProgress cb,
                 CollectAsk ask, void *ctx)
{
    ShareGate gate;
    Lanas *la;
    Node *c;
    const char *why;
    char provider[ST_NAME_LEN];
    DWORD start;
    int i, enumRc;

    if (!nd->browseRead) {
        why = rec_find(&m->browse, PG_BROWSING, "BrowseList.Result");
        rec_addf(&m->browse, PG_BROWSING, "Computers", "n/a (no browse "
                 "list%s%s)", (LPSTR)(why != NULL ? ": " : ""),
                 (LPSTR)(why != NULL ? why : ""));
        return;
    }
    for (i = 0; i < nd->nStation; i++)
        if (node_new(m->stations, NK_STATION, nd->station[i],
                     nd->station[i]) == NULL)
            break;
    la = (Lanas *)mem_alloc(sizeof(*la));
    if (la != NULL) {
        la->n = lana_read(la->l, LANA_MAX, &enumRc);
        if (la->n < 0)
            la->n = 0;
    }
    if (model_nstations(m) == 0)
        rec_add(&m->browse, PG_BROWSING, "Computers",
                "none (the browse list is empty)");
    else
        rec_addf(&m->browse, PG_BROWSING, "Computers", "%d checked",
                 model_nstations(m));
    mem_zero(&gate, sizeof(gate));
    gate.browse = &m->browse;
    gate.mode = shares;
    gate.ask = ask;
    gate.ctx = ctx;
    why = rec_find(&m->browse, PG_BROWSING, "BrowseList.Provider");
    s_cpy(provider, why != NULL ? why : "", sizeof(provider));
    start = GetTickCount();
    for (i = 0, c = m->stations->child; c != NULL; c = c->next, i++) {
        if (cb != NULL)
            cb(ctx, CK__N + i, 0);
        if (la == NULL) {
            check_set(c, ST_ERROR, "Not checked: out of memory");
        } else if (GetTickCount() - start - gate.waited > ST_BUDGET_MS) {
            check_set(c, ST_INFO, "Not checked: time limit");
            rec_addna(&c->rec, PG_CHECK, "Note", "the checks of all "
                      "computers together stop after 2 minutes");
        } else {
            one(nd, la, provider, &gate, c);
        }
        check_result_row(c);
        if (cb != NULL)
            cb(ctx, CK__N + i, 1);
    }
    mem_free(la);
}

/*
 * The checks of the Diagnosis page and the order of a run. See
 * collect.h.
 */
#include "collect.h"
#include "netdata.h"
#include "netapi.h"
#include "netreg.h"
#include "ipinfo.h"
#include "browse.h"
#include "station.h"
#include "report.h"
#include "sysinfo.h"
#include "nbt.h"

#define DNS_WAIT_MS 2000

static void hint(Node *c, const char *text)
{
    rec_add(&c->rec, PG_CHECK, "Hint", text);
}

static void running(Model *m, int id, CollectProgress cb, void *ctx)
{
    check_set(m->check[id], ST_RUNNING, "Checking...");
    if (cb != NULL)
        cb(ctx, id, 0);
}

/* Puts the result in front of the rows of the check, for its Details
 * sheet. */
static void done(Model *m, int id, CollectProgress cb, void *ctx)
{
    check_result_row(m->check[id]);
    if (cb != NULL)
        cb(ctx, id, 1);
}

/* --- network adapter --- */

static void adapter_state(const NetData *nd, const NdAdapter *a, char *dst,
                          int cap)
{
    if ((a->configFlags & 1) || (a->csConfigFlags & 1))
        s_cpy(dst, "disabled", cap);
    else if (!nd->cmRead)
        s_cpy(dst, "installed, state unknown (no Config Manager data)", cap);
    else if (!a->present)
        s_cpy(dst, "not present (no devnode)", cap);
    else if (a->problem != 0)
        s_fmt(dst, cap, "problem %lu: %s", a->problem,
              (LPSTR)nr_problem_text(a->problem));
    else
        s_cpy(dst, "working", cap);
}

static void check_adapter(NetData *nd, Node *c)
{
    char state[96], key[32];
    const NdAdapter *a, *good = NULL, *bad = NULL;
    int i, real = 0;

    if (!nd->is9x) {
        check_set(c, ST_INFO, "Not checked: not Windows 9x");
        hint(c, "The registry layout read here is that of Windows 95, 98 "
             "and ME.");
        return;
    }
    if (!nd->enumRead) {
        check_set(c, ST_ERROR, "HKLM\\Enum cannot be read");
        return;
    }
    for (i = 0; i < nd->nAd; i++) {
        a = &nd->ad[i];
        adapter_state(nd, a, state, sizeof(state));
        s_fmt(key, sizeof(key), "Adapter[%d]", i);
        rec_addf(&c->rec, PG_CHECK, key, "%s: %s%s", (LPSTR)a->desc,
                 (LPSTR)state, (LPSTR)(a->isVirtual ? " (virtual)" : ""));
        if (a->isVirtual)
            continue;
        real++;
        if (nr_adapter_ok(nd, a)) {
            if (good == NULL)
                good = a;
        } else if (bad == NULL) {
            bad = a;
        }
    }
    if (good != NULL && bad == NULL && !nd->cmRead) {
        check_set(c, ST_WARN, "%s: state unknown", (LPSTR)good->desc);
        hint(c, "HKEY_DYN_DATA\\Config Manager cannot be read, so it is not "
             "known whether Windows started the card.");
    } else if (good != NULL && bad == NULL) {
        check_set(c, ST_OK, "%s", (LPSTR)good->desc);
    } else if (good != NULL) {
        adapter_state(nd, bad, state, sizeof(state));
        check_set(c, ST_WARN, "%s works; %s: %s", (LPSTR)good->desc,
                  (LPSTR)bad->desc, (LPSTR)state);
        hint(c, "One card works. The other card is listed in Device "
             "Manager with its problem; remove it there if it is not in "
             "the computer any more.");
    } else if (bad != NULL) {
        adapter_state(nd, bad, state, sizeof(state));
        check_set(c, ST_ERROR, "%s: %s", (LPSTR)bad->desc, (LPSTR)state);
        if (!bad->present)
            hint(c, "Windows has a driver for this card, but the card was "
                 "not found at start. Check that it sits in its slot, that "
                 "the BIOS gives it resources (PnP OS setting, PCI IRQ) and, "
                 "for an ISA card, that its jumpers match the Resources tab.");
        else if (bad->problem == 22 || (bad->configFlags & 1)
                 || (bad->csConfigFlags & 1))
            hint(c, "The card is disabled in Device Manager (Properties > "
                 "General > Device usage).");
        else
            hint(c, "Open Device Manager, Network adapters, and the "
                 "Properties of the card: the Resources tab shows conflicts, "
                 "the Driver tab the driver files.");
    } else if (real == 0 && nd->nAd > 0) {
        check_set(c, ST_ERROR, "Only a Dial-Up Adapter, no network card");
        hint(c, "Install the driver of the network card: Control Panel > "
             "Add New Hardware, or Network > Add > Adapter.");
    } else {
        check_set(c, ST_ERROR, "No network adapter installed");
        hint(c, "Install the network card and its driver: Control Panel > "
             "Add New Hardware, or Network > Add > Adapter.");
    }
    rec_add(&c->rec, PG_CHECK, "Note", "The cable (link) state is not "
            "visible to Windows 9x programs.");
}

/* --- protocols and bindings --- */

/* The working real adapter whose TCP/IP binding is used, or NULL. */
static NdAdapter *main_adapter(NetData *nd)
{
    int i;

    for (i = 0; i < nd->nAd; i++)
        if (!nd->ad[i].isVirtual && nr_adapter_ok(nd, &nd->ad[i])
            && nd->ad[i].tcp >= 0)
            return &nd->ad[i];
    for (i = 0; i < nd->nAd; i++)
        if (!nd->ad[i].isVirtual && nr_adapter_ok(nd, &nd->ad[i]))
            return &nd->ad[i];
    return NULL;
}

static int binds(const NdComp *c, const char *component)
{
    int i;

    for (i = 0; i < c->nBind; i++)
        if (nd_is(c->bind[i], component))
            return 1;
    return 0;
}

static int has_comp(const NetData *nd, const char *component)
{
    int i;

    for (i = 0; i < nd->nComp; i++)
        if (nd_is(nd->comp[i].id, component))
            return 1;
    return 0;
}

static void winsock_test(NetData *nd, Model *m)
{
    SOCKET s;

    nd->winsockOk = net_has_winsock();
    if (!nd->winsockOk) {
        rec_addf(&m->sys, PG_SYSTEM, "Winsock", "n/a (%s, error %d)",
                 (LPSTR)(g_net.ws == NULL ? "no WSOCK32.DLL"
                         : "WSAStartup failed"), g_net.wsError);
        return;
    }
    rec_addf(&m->sys, PG_SYSTEM, "Winsock", "%s", (LPSTR)g_net.wsa.szDescription);
    s = sk_udp(0);
    nd->udpOk = s != INVALID_SOCKET;
    if (!nd->udpOk)
        rec_addf(&m->sys, PG_SYSTEM, "Winsock.UDP", "socket failed, error %d",
                 g_net.WSAGetLastError());
    sk_close(s);
}

static void check_protocols(NetData *nd, Node *c)
{
    const NdAdapter *a;
    const NdComp *tcp;
    int i;

    rec_add(&c->rec, PG_CHECK, "Computer", nd->computer);
    rec_add(&c->rec, PG_CHECK, "Workgroup", nd->workgroup);
    rec_add(&c->rec, PG_CHECK, "PrimaryLogon", nd->primaryLogon);
    for (i = 0; i < nd->nComp; i++)
        rec_addf(&c->rec, PG_CHECK, "Component", "%s (%s)",
                 (LPSTR)nd->comp[i].desc, (LPSTR)nd->comp[i].id);
    rec_add(&c->rec, PG_CHECK, "Winsock", nd->winsockOk
            ? (nd->udpOk ? "working" : "started, but no UDP socket")
            : "not available");
    if (!nd->is9x) {
        if (nd->winsockOk && nd->udpOk)
            check_set(c, ST_INFO, "TCP/IP works (bindings not checked: "
                      "not Windows 9x)");
        else
            check_set(c, ST_ERROR, "TCP/IP does not work");
        return;
    }
    a = main_adapter(nd);
    if (!has_comp(nd, "MSTCP")) {
        check_set(c, ST_ERROR, "TCP/IP is not installed");
        hint(c, "Control Panel > Network > Add > Protocol > Microsoft > "
             "TCP/IP. NetBEUI or IPX/SPX alone do not reach Samba or newer "
             "Windows.");
        return;
    }
    if (!has_comp(nd, "VREDIR")) {
        check_set(c, ST_ERROR, "Client for Microsoft Networks is not "
                  "installed");
        hint(c, "Control Panel > Network > Add > Client > Microsoft > "
             "Client for Microsoft Networks. Without it there is no "
             "Network Neighborhood.");
        return;
    }
    if (a == NULL) {
        check_set(c, ST_ERROR, "No working network card to bind to");
        hint(c, "Fix the Network adapter check first.");
        return;
    }
    if (a->tcp < 0) {
        check_set(c, ST_ERROR, "TCP/IP is not bound to %s", (LPSTR)a->desc);
        hint(c, "Control Panel > Network: add TCP/IP for this card "
             "(Add > Protocol), or check Bindings in the card's Properties.");
        return;
    }
    tcp = &nd->comp[a->tcp];
    if (!binds(tcp, "VREDIR")) {
        check_set(c, ST_ERROR, "Client for Microsoft Networks is not bound "
                  "to TCP/IP");
        hint(c, "Control Panel > Network > TCP/IP -> (card) > Properties > "
             "Bindings: check Client for Microsoft Networks. Without this "
             "binding there is no NetBIOS over TCP/IP.");
        return;
    }
    if (!nd->winsockOk || !nd->udpOk) {
        check_set(c, ST_ERROR, "TCP/IP is installed but not running");
        hint(c, "Restart Windows. If it stays so, remove and add TCP/IP "
             "again in Control Panel > Network.");
        return;
    }
    if (nd->workgroup[0] == 0) {
        check_set(c, ST_WARN, "TCP/IP and Client for Microsoft Networks; "
                  "no workgroup");
        hint(c, "Set the workgroup in Control Panel > Network > "
             "Identification.");
        return;
    }
    check_set(c, ST_OK, "TCP/IP + Client for Microsoft Networks, "
              "workgroup %s", (LPSTR)nd->workgroup);
    if (has_comp(nd, "NETBEUI") || has_comp(nd, "NWLINK"))
        rec_add(&c->rec, PG_CHECK, "Note", "NetBEUI or IPX/SPX is also "
                "installed; Samba and Windows 2000 and later use only "
                "TCP/IP.");
}

/* --- IP address --- */

static int is_apipa(DWORD ip)
{
    return (ip >> 16) == 0xA9FE;        /* 169.254.0.0/16 */
}

static int usable(DWORD ip)
{
    return ip != 0 && (ip >> 24) != 127 && !is_apipa(ip);
}

static void check_ip(NetData *nd, Node *c)
{
    char ip[20], mask[20], srv[20], key[32];
    const NdAdapter *a = main_adapter(nd);
    const NdIf *f, *good = NULL, *apipa = NULL;
    int i, zero = 0;

    for (i = 0; i < nd->nIf; i++) {
        f = &nd->ifs[i];
        ip_text(ip, sizeof(ip), f->ip);
        ip_text(mask, sizeof(mask), f->mask);
        s_fmt(key, sizeof(key), "Address[%d]", i);
        if (f->mask != 0)
            rec_addf(&c->rec, PG_CHECK, key, "%s/%s%s%s", (LPSTR)ip,
                     (LPSTR)mask, (LPSTR)(f->desc[0] ? " " : ""),
                     (LPSTR)f->desc);
        else
            rec_addf(&c->rec, PG_CHECK, key, "%s%s%s", (LPSTR)ip,
                     (LPSTR)(f->desc[0] ? " " : ""), (LPSTR)f->desc);
        if (usable(f->ip) && good == NULL)
            good = f;
        else if (is_apipa(f->ip) && apipa == NULL)
            apipa = f;
        else if (f->ip == 0)
            zero++;
    }
    if (a != NULL && a->tcp >= 0)
        rec_add(&c->rec, PG_CHECK, "Setting", a->dhcp
                ? "obtain an IP address automatically (DHCP)"
                : "specify an IP address");
    if (!nd->winsockOk) {
        check_set(c, ST_ERROR, "Not checked: TCP/IP is not working");
        return;
    }
    if (good != NULL) {
        ip_text(ip, sizeof(ip), good->ip);
        ip_text(mask, sizeof(mask), good->mask);
        if (good->dhcp > 0 && good->dhcpServer == 0) {
            check_set(c, ST_OK, "%s/%s from DHCP", (LPSTR)ip, (LPSTR)mask);
        } else if (good->dhcp > 0) {
            ip_text(srv, sizeof(srv), good->dhcpServer);
            check_set(c, ST_OK, "%s/%s from DHCP server %s", (LPSTR)ip,
                      (LPSTR)mask, (LPSTR)srv);
        } else if (good->mask != 0) {
            check_set(c, ST_OK, "%s/%s%s", (LPSTR)ip, (LPSTR)mask,
                      (LPSTR)(good->dhcp == 0 ? " (static)" : ""));
        } else {
            check_set(c, ST_OK, "%s", (LPSTR)ip);
        }
        return;
    }
    if (apipa != NULL) {
        ip_text(ip, sizeof(ip), apipa->ip);
        check_set(c, ST_ERROR, "No DHCP answer: automatic address %s",
                  (LPSTR)ip);
        hint(c, "Windows found no DHCP server and gave itself a 169.254.x.x "
             "address. Check the cable and the DHCP server (router), then "
             "run winipcfg > Renew All, or set a static address in Network "
             "> TCP/IP > Properties.");
        return;
    }
    if (a != NULL && a->tcp >= 0 && !a->dhcp) {
        check_set(c, ST_ERROR, "Static address set, but not in use");
        hint(c, "Restart Windows after changing the TCP/IP settings.");
        return;
    }
    check_set(c, ST_ERROR, zero ? "No address: DHCP server did not answer"
                                : "No IP address");
    hint(c, "With 'obtain an IP address automatically' Windows needs a DHCP "
         "server (usually the router). Check the cable and run winipcfg > "
         "Renew All, or set a static address in Network > TCP/IP > "
         "Properties.");
}

/* --- gateway --- */

static void check_gateway(NetData *nd, Node *c)
{
    char ip[20];
    DWORD gw[ND_MAX_SRV], rtt;
    int i, j, k, n = 0, r, ok = 0;

    for (i = 0; i < nd->nIf; i++)
        for (j = 0; j < nd->ifs[i].nGw; j++) {
            for (k = 0; k < n && gw[k] != nd->ifs[i].gw[j]; k++)
                ;
            if (k == n && n < ND_MAX_SRV)
                gw[n++] = nd->ifs[i].gw[j];
        }
    if (n == 0) {
        check_set(c, ST_WARN, "No default gateway");
        hint(c, "Not needed for Network Neighborhood in one subnet; needed "
             "for the Internet and other subnets.");
        return;
    }
    for (i = 0; i < n; i++) {
        ip_text(ip, sizeof(ip), gw[i]);
        r = net_ping(gw[i], 1000, &rtt);
        if (r < 0) {
            check_set(c, ST_INFO, "%s (not pinged: no ICMP.DLL)", (LPSTR)ip);
            return;
        }
        if (r == 0)
            r = net_ping(gw[i], 1000, &rtt);
        rec_addf(&c->rec, PG_CHECK, "Ping", "%s: %s", (LPSTR)ip,
                 (LPSTR)(r > 0 ? "answered" : "no answer"));
        if (r > 0 && !ok) {
            ok = 1;
            check_set(c, ST_OK, "%s answers (%lu ms)", (LPSTR)ip, rtt);
        }
    }
    if (!ok) {
        ip_text(ip, sizeof(ip), gw[0]);
        check_set(c, ST_WARN, "%s does not answer ping", (LPSTR)ip);
        hint(c, "The gateway does not answer: a wrong gateway address, a "
             "router that ignores ping, or no connection at all.");
    }
}

/* --- DNS --- */

static void check_dns(const NetData *nd, Node *c)
{
    BYTE q[32], ans[512];
    char ip[20];
    SOCKET s;
    WORD id = 0x4E44;
    DWORD start, spent;
    int i, n, rcode, an, ok = 0;

    if (nd->nDns == 0) {
        check_set(c, ST_INFO, "No DNS server configured");
        hint(c, "Not needed for Network Neighborhood; needed for Internet "
             "names (Network > TCP/IP > DNS Configuration, or from DHCP).");
        return;
    }
    if (!nd->udpOk) {
        check_set(c, ST_ERROR, "Not checked: TCP/IP is not working");
        return;
    }
    for (i = 0; i < nd->nDns; i++) {
        ip_text(ip, sizeof(ip), nd->dns[i]);
        n = dns_query_root(q, sizeof(q), id);
        s = sk_udp(0);
        rcode = -1;
        if (s != INVALID_SOCKET && sk_sendto(s, nd->dns[i], DNS_PORT, q, n)) {
            start = GetTickCount();
            while ((spent = GetTickCount() - start) < DNS_WAIT_MS) {
                n = sk_recvfrom(s, ans, sizeof(ans), NULL,
                                DNS_WAIT_MS - spent);
                if (n <= 0)
                    break;
                if (dns_parse(ans, n, id, &rcode, &an))
                    break;
            }
        }
        sk_close(s);
        rec_addf(&c->rec, PG_CHECK, "Server", "%s: %s", (LPSTR)ip,
                 (LPSTR)(rcode < 0 ? "no answer" : rcode == 0 ? "answered"
                         : "answered with an error"));
        if (rcode >= 0 && !ok) {
            ok = 1;
            check_set(c, ST_OK, "%s answers", (LPSTR)ip);
        }
        id++;
    }
    if (!ok) {
        ip_text(ip, sizeof(ip), nd->dns[0]);
        check_set(c, ST_WARN, "%s does not answer", (LPSTR)ip);
        hint(c, "No DNS server answered: Internet names will not resolve. "
             "Check the DNS server addresses.");
    }
}

/* --- WINS --- */

static void check_wins(NetData *nd, Node *c)
{
    DWORD wins[ND_MAX_SRV], found[NB_MAX_ADDR];
    char ip[20];
    int i, j, k, n = 0, r, ok = 0;

    for (i = 0; i < nd->nIf; i++)
        for (j = 0; j < nd->ifs[i].nWins; j++) {
            for (k = 0; k < n && wins[k] != nd->ifs[i].wins[j]; k++)
                ;
            if (k == n && n < ND_MAX_SRV)
                wins[n++] = nd->ifs[i].wins[j];
        }
    for (i = 0; i < nd->nAd; i++)
        for (j = 0; j < nd->ad[i].nWins; j++) {
            for (k = 0; k < n && wins[k] != nd->ad[i].wins[j]; k++)
                ;
            if (k == n && n < ND_MAX_SRV)
                wins[n++] = nd->ad[i].wins[j];
        }
    if (n == 0) {
        check_set(c, ST_INFO, "No WINS server (names by broadcast)");
        hint(c, "Usual in a small network: names and the master browser "
             "are found by broadcast within the subnet.");
        return;
    }
    if (!nd->udpOk) {
        check_set(c, ST_ERROR, "Not checked: TCP/IP is not working");
        return;
    }
    for (i = 0; i < n; i++) {
        ip_text(ip, sizeof(ip), wins[i]);
        r = nb_query(wins[i], 0, nd->workgroup, NB_SFX_DMB, found,
                     NB_MAX_ADDR);
        if (r == 0)
            r = nb_query(wins[i], 0, nd->workgroup, NB_SFX_LMB, found,
                         NB_MAX_ADDR);
        rec_addf(&c->rec, PG_CHECK, "Server", "%s: %s", (LPSTR)ip,
                 (LPSTR)(r > 0 ? "knows the workgroup" : r == -2
                         ? "answered (workgroup not registered)"
                         : "no answer"));
        if (r != 0 && r != -1 && !ok) {
            ok = 1;
            check_set(c, ST_OK, "%s answers", (LPSTR)ip);
        }
    }
    if (!ok) {
        ip_text(ip, sizeof(ip), wins[0]);
        check_set(c, ST_WARN, "%s does not answer", (LPSTR)ip);
        hint(c, "The WINS server does not answer name queries. Remove it "
             "from Network > TCP/IP > WINS Configuration if it no longer "
             "exists.");
    }
}

/* --- the run --- */

Model *collect_new(void)
{
    return model_new();
}

void collect_run(Model *m, int shares, CollectProgress cb, CollectAsk ask,
                 void *ctx)
{
    NetData *nd;

    nd = (NetData *)mem_alloc(sizeof(NetData));
    if (nd == NULL) {
        check_set(m->check[CK_ADAPTER], ST_ERROR, "Out of memory");
        done(m, CK_ADAPTER, cb, ctx);
        return;
    }
    nd->is9x = g_is9x;
    report_stamp(m);
    sysinfo_collect(&m->sys);
    net_load();

    running(m, CK_ADAPTER, cb, ctx);
    netreg_collect(nd, m);
    if (nd->computer[0] == 0) {
        DWORD len = sizeof(nd->computer);
        if (!GetComputerNameA(nd->computer, &len))
            nd->computer[0] = 0;
    }
    check_adapter(nd, m->check[CK_ADAPTER]);
    done(m, CK_ADAPTER, cb, ctx);

    running(m, CK_PROTOCOLS, cb, ctx);
    winsock_test(nd, m);
    check_protocols(nd, m->check[CK_PROTOCOLS]);
    done(m, CK_PROTOCOLS, cb, ctx);

    running(m, CK_IP, cb, ctx);
    ipinfo_collect(nd, m);
    check_ip(nd, m->check[CK_IP]);
    done(m, CK_IP, cb, ctx);

    running(m, CK_BROWSER, cb, ctx);
    browse_check(nd, m, m->check[CK_BROWSER]);
    done(m, CK_BROWSER, cb, ctx);

    running(m, CK_GATEWAY, cb, ctx);
    check_gateway(nd, m->check[CK_GATEWAY]);
    done(m, CK_GATEWAY, cb, ctx);

    running(m, CK_DNS, cb, ctx);
    check_dns(nd, m->check[CK_DNS]);
    done(m, CK_DNS, cb, ctx);

    running(m, CK_WINS, cb, ctx);
    check_wins(nd, m->check[CK_WINS]);
    done(m, CK_WINS, cb, ctx);

    station_run(nd, m, shares, cb, ask, ctx);

    mem_free(nd);
}

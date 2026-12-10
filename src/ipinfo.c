/*
 * IP addresses in use. See ipinfo.h.
 *
 * Windows 98 and later: GetAdaptersInfo of IPHLPAPI.DLL gives address,
 * mask, gateway, DHCP server and lease per adapter. Windows 95 has no
 * IPHLPAPI (and WSOCK32 of Windows 95 RTM exports no WsControl by
 * name), so there the addresses come from gethostbyname of the own host
 * name, and the masks from the TCP/IP settings or the DHCP lease in the
 * registry (docs/VERIFY.md items 4, 7 and 11).
 */
#include "ipinfo.h"
#include "netapi.h"
#include "netreg.h"
#include "nbt.h"
#include "reg.h"

#define DHCP_KEY "System\\CurrentControlSet\\Services\\VxD\\DHCP"

/* A lease of HKLM\...\VxD\DHCP\DhcpInfoNN: named values on Windows 98
 * SE, one binary DhcpInfo value on Windows 95 (docs/VERIFY.md item 7). */
typedef struct {
    DWORD ip;
    DWORD mask;
    DWORD server;
    DWORD expires;
    BYTE  mac[8];
    int   macLen;
    DWORD gw[ND_MAX_SRV];
    int   nGw;
    DWORD dns[ND_MAX_SRV];
    int   nDns;
    DWORD wins[ND_MAX_SRV];
    int   nWins;
} Lease;

#define MAX_LEASE 8
static Lease s_lease[MAX_LEASE];
static int s_nLease;

static DWORD be32(const BYTE *p)
{
    return ((DWORD)p[0] << 24) | ((DWORD)p[1] << 16) | ((DWORD)p[2] << 8)
         | (DWORD)p[3];
}

static DWORD le32(const BYTE *p)
{
    return (DWORD)p[0] | ((DWORD)p[1] << 8) | ((DWORD)p[2] << 16)
         | ((DWORD)p[3] << 24);
}

/* Addresses of one DHCP option of OptionInfo (code, length, data). */
static int option_ips(const BYTE *p, DWORD n, int code, DWORD *list, int cap)
{
    DWORD off = 0, len, i;
    int got = 0;

    while (off + 2 <= n) {
        len = p[off + 1];
        if (p[off] == 0xFF || off + 2 + len > n)
            break;
        if (p[off] == code)
            for (i = 0; i + 4 <= len && got < cap; i += 4)
                list[got++] = be32(p + off + 2 + i);
        off += 2 + len;
    }
    return got;
}

static void read_leases(Record *sys)
{
    char name[RG_NAME], path[RG_PATH], pfx[32];
    const BYTE *d;
    HKEY k, l;
    DWORD i, n, hw;
    Lease *ls;

    s_nLease = 0;
    if (reg_open(HKEY_LOCAL_MACHINE, DHCP_KEY, &k) != ERROR_SUCCESS)
        return;
    for (i = 0; s_nLease < MAX_LEASE && reg_subkey(k, i, name, sizeof(name));
         i++) {
        if (!s_starti(name, "DhcpInfo") || reg_open(k, name, &l)
                                           != ERROR_SUCCESS)
            continue;
        ls = &s_lease[s_nLease];
        mem_zero(ls, sizeof(*ls));
        d = reg_data();
        if (reg_bin(l, "DhcpIPAddress") == 4)
            ls->ip = be32(d);
        if (reg_bin(l, "DhcpSubnetMask") == 4)
            ls->mask = be32(d);
        if (reg_bin(l, "DhcpServer") == 4)
            ls->server = be32(d);
        if (reg_bin(l, "LeaseTerminatesTime") == 4)
            ls->expires = le32(d);
        n = reg_bin(l, "HardwareAddress");
        if (n > 0 && n <= sizeof(ls->mac)) {
            mem_copy(ls->mac, d, n);
            ls->macLen = (int)n;
        }
        /* Windows 95: one binary value; offsets from a lease of
         * Windows 95 RTM (docs/VERIFY.md item 7). */
        n = reg_bin(l, "DhcpInfo");
        if (ls->ip == 0 && n >= 45) {
            ls->ip = be32(d + 4);
            ls->mask = be32(d + 8);
            ls->server = be32(d + 12);
            ls->expires = le32(d + 36);
            hw = le32(d + 40);
            if (hw > 0 && hw <= sizeof(ls->mac) && 45 + hw <= n) {
                mem_copy(ls->mac, d + 45, hw);
                ls->macLen = (int)hw;
            }
        }
        n = reg_bin(l, "OptionInfo");
        if (n > 0) {
            ls->nGw = option_ips(d, n, 3, ls->gw, ND_MAX_SRV);
            ls->nDns = option_ips(d, n, 6, ls->dns, ND_MAX_SRV);
            ls->nWins = option_ips(d, n, 44, ls->wins, ND_MAX_SRV);
        }
        s_fmt(path, sizeof(path), "%s\\" DHCP_KEY "\\%s", (LPSTR)RG_HKLM,
              (LPSTR)name);
        s_fmt(pfx, sizeof(pfx), "DHCP.%s.", (LPSTR)name);
        reg_dump(l, path, sys, PG_SYSTEM, pfx);
        RegCloseKey(l);
        s_nLease++;
    }
    RegCloseKey(k);
}

static const Lease *lease_of(DWORD ip)
{
    int i;

    for (i = 0; i < s_nLease; i++)
        if (s_lease[i].ip == ip && ip != 0)
            return &s_lease[i];
    return NULL;
}

static int parse_ip_string(const IP_ADDR_STRING *s, DWORD *list, int cap)
{
    int n = 0;
    DWORD ip;

    for (; s != NULL && n < cap; s = s->Next)
        if (ip_parse(s->IpAddress.String, &ip) && ip != 0)
            list[n++] = ip;
    return n;
}

/* MAC 44-45-53-54-xx-xx ("DEST"): the Dial-Up Adapter of Windows 9x. */
static int if_dialup(const IP_ADAPTER_INFO *a)
{
    return a->AddressLength >= 4 && a->Address[0] == 0x44
        && a->Address[1] == 0x45 && a->Address[2] == 0x53
        && a->Address[3] == 0x54;
}

/* Registry adapter whose static address is among those of a, -1 = none. */
static int static_match(const NetData *nd, const IP_ADAPTER_INFO *a)
{
    const IP_ADDR_STRING *s;
    DWORD ip;
    int j;

    for (j = 0; j < nd->nAd; j++) {
        if (nd->ad[j].tcp < 0 || nd->ad[j].dhcp || nd->ad[j].cfgIp == 0)
            continue;
        for (s = &a->IpAddressList; s != NULL; s = s->Next)
            if (ip_parse(s->IpAddress.String, &ip) && ip == nd->ad[j].cfgIp)
                return j;
    }
    return -1;
}

/*
 * The registry adapter of the IPHLPAPI adapter a, -1 = not known. The
 * Description of Windows 98 is the vendor text of the driver cut to 34
 * bytes (docs/VERIFY.md item 19), and the registry holds no MAC of a
 * card, so the match is: the adapter with a static address of a; else,
 * when IPHLPAPI lists one adapter of a's kind (card or Dial-Up) besides
 * the static matches and the registry has one working adapter of that
 * kind besides them, that one.
 */
static int match_adapter(const NetData *nd, const IP_ADAPTER_INFO *info,
                         const IP_ADAPTER_INFO *a)
{
    const IP_ADAPTER_INFO *x;
    int j, nIf = 0, nAd = 0, found = -1, kind = if_dialup(a), taken;

    j = static_match(nd, a);
    if (j >= 0)
        return j;
    for (x = info; x != NULL; x = x->Next)
        if (if_dialup(x) == kind && static_match(nd, x) < 0)
            nIf++;
    for (j = 0; j < nd->nAd; j++) {
        if (nd->ad[j].tcp < 0 || !nr_adapter_ok(nd, &nd->ad[j])
            || nd->ad[j].isVirtual != kind)
            continue;
        taken = 0;
        for (x = info; x != NULL && !taken; x = x->Next)
            taken = static_match(nd, x) == j;
        if (!taken) {
            nAd++;
            found = j;
        }
    }
    return nIf == 1 && nAd == 1 ? found : -1;
}

static int from_iphlpapi(NetData *nd)
{
    IP_ADAPTER_INFO *info, *a;
    const IP_ADDR_STRING *s;
    ULONG len = 0;
    NdIf *f;
    DWORD r;
    int j;

    if (g_net.GetAdaptersInfo == NULL)
        return 0;
    r = g_net.GetAdaptersInfo(NULL, &len);
    if (r != ERROR_BUFFER_OVERFLOW || len == 0 || len > 65536)
        return 0;
    info = (IP_ADAPTER_INFO *)mem_alloc(len);
    if (info == NULL)
        return 0;
    if (g_net.GetAdaptersInfo(info, &len) != ERROR_SUCCESS) {
        mem_free(info);
        return 0;
    }
    for (a = info; a != NULL; a = a->Next) {
        j = match_adapter(nd, info, a);
        for (s = &a->IpAddressList; s != NULL && nd->nIf < ND_MAX_IF;
             s = s->Next) {
            f = &nd->ifs[nd->nIf++];
            mem_zero(f, sizeof(*f));
            ip_parse(s->IpAddress.String, &f->ip);
            ip_parse(s->IpMask.String, &f->mask);
            if (j >= 0) {
                s_cpy(f->desc, nd->ad[j].desc, sizeof(f->desc));
                s_cpy(f->winDesc, a->Description, sizeof(f->winDesc));
            } else {
                s_cpy(f->desc, a->Description, sizeof(f->desc));
            }
            f->macLen = a->AddressLength <= sizeof(f->mac)
                        ? (int)a->AddressLength : 0;
            mem_copy(f->mac, a->Address, (DWORD)f->macLen);
            f->dhcp = a->DhcpEnabled != 0;
            ip_parse(a->DhcpServer.IpAddress.String, &f->dhcpServer);
            f->leaseExpires = (long)a->LeaseExpires;
            f->nGw = parse_ip_string(&a->GatewayList, f->gw, ND_MAX_SRV);
            if (a->HaveWins) {
                f->nWins = parse_ip_string(&a->PrimaryWinsServer, f->wins,
                                           ND_MAX_SRV);
                f->nWins += parse_ip_string(&a->SecondaryWinsServer,
                                            f->wins + f->nWins,
                                            ND_MAX_SRV - f->nWins);
            }
        }
    }
    mem_free(info);
    nd->ifSource = "GetAdaptersInfo";
    return 1;
}

static void from_hostname(NetData *nd)
{
    char host[256];
    const struct hostent *he;
    const Lease *ls;
    NdIf *f;
    int i, j, n, card = 0;

    if (!g_net.wsStarted || g_net.gethostname(host, sizeof(host)) != 0)
        return;
    he = g_net.gethostbyname(host);
    nd->ifSource = "gethostbyname";
    if (he == NULL || he->h_addrtype != AF_INET || he->h_length != 4)
        return;
    for (i = 0; he->h_addr_list[i] != NULL && nd->nIf < ND_MAX_IF; i++) {
        f = &nd->ifs[nd->nIf++];
        mem_zero(f, sizeof(*f));
        f->ip = be32((const BYTE *)he->h_addr_list[i]);
        f->dhcp = -1;
        ls = lease_of(f->ip);
        if (ls != NULL) {
            f->dhcp = 1;
            f->mask = ls->mask;
            f->dhcpServer = ls->server;
            f->leaseExpires = (long)ls->expires;
            f->nGw = ls->nGw;
            mem_copy(f->gw, ls->gw, sizeof(f->gw));
            f->nWins = ls->nWins;
            mem_copy(f->wins, ls->wins, sizeof(f->wins));
            f->macLen = ls->macLen;
            mem_copy(f->mac, ls->mac, sizeof(f->mac));
        }
        /* An address from DHCP (a Dial-Up connection has no lease) on the
         * only working card with TCP/IP: that card. */
        if (ls != NULL && !(ls->macLen >= 4 && ls->mac[0] == 0x44
                            && ls->mac[1] == 0x45 && ls->mac[2] == 0x53
                            && ls->mac[3] == 0x54)) {
            n = 0;
            for (j = 0; j < nd->nAd; j++)
                if (nd->ad[j].tcp >= 0 && !nd->ad[j].isVirtual
                    && nr_adapter_ok(nd, &nd->ad[j])) {
                    n++;
                    card = j;
                }
            if (n == 1)
                s_cpy(f->desc, nd->ad[card].desc, sizeof(f->desc));
        }
        /* a static address: mask and gateways of the adapter settings */
        for (j = 0; j < nd->nAd; j++) {
            if (nd->ad[j].tcp < 0 || nd->ad[j].dhcp
                || nd->ad[j].cfgIp != f->ip)
                continue;
            f->dhcp = 0;
            f->mask = nd->ad[j].cfgMask;
            f->nGw = nd->ad[j].nGw;
            mem_copy(f->gw, nd->ad[j].gw, sizeof(f->gw));
            s_cpy(f->desc, nd->ad[j].desc, sizeof(f->desc));
        }
    }
}

static void dns_servers(NetData *nd)
{
    const Lease *ls;
    NdFixedInfo *fi;
    ULONG len = 0;
    int i;

    if (nd->nDns == 0 && g_net.GetNetworkParams != NULL
        && g_net.GetNetworkParams(NULL, &len) == ERROR_BUFFER_OVERFLOW
        && len > 0 && len <= 65536
        && (fi = (NdFixedInfo *)mem_alloc(len)) != NULL) {
        if (g_net.GetNetworkParams(fi, &len) == ERROR_SUCCESS)
            nd->nDns = parse_ip_string(&fi->DnsServerList, nd->dns,
                                       ND_MAX_SRV);
        if (nd->nDns > 0)
            nd->dnsSource = "GetNetworkParams";
        mem_free(fi);
    }
    /* The lease of an address in use from DHCP; DhcpInfoNN stays in the
     * registry after a change to a static address. */
    for (i = 0; nd->nDns == 0 && i < nd->nIf; i++) {
        ls = nd->ifs[i].dhcp > 0 ? lease_of(nd->ifs[i].ip) : NULL;
        if (ls != NULL && ls->nDns > 0) {
            nd->nDns = ls->nDns;
            mem_copy(nd->dns, ls->dns, sizeof(nd->dns));
            nd->dnsSource = "DHCP lease";
        }
    }
}

void ipinfo_collect(NetData *nd, Model *m)
{
    char text[64], key[48], ip[20], mask[20];
    const NdIf *f;
    int i, j;

    read_leases(&m->sys);
    if (!from_iphlpapi(nd))
        from_hostname(nd);
    dns_servers(nd);
    rec_add(&m->sys, PG_SYSTEM, "IP.Source",
            nd->ifSource != NULL ? nd->ifSource
                                 : "n/a (no IPHLPAPI and no Winsock)");
    for (i = 0; i < nd->nIf; i++) {
        f = &nd->ifs[i];
        ip_text(ip, sizeof(ip), f->ip);
        ip_text(mask, sizeof(mask), f->mask);
        s_fmt(key, sizeof(key), "IP[%d]", i);
        if (f->mask != 0)
            rec_addf(&m->sys, PG_SYSTEM, key, "%s/%s%s%s", (LPSTR)ip,
                     (LPSTR)mask, (LPSTR)(f->desc[0] ? " " : ""),
                     (LPSTR)f->desc);
        else
            rec_addf(&m->sys, PG_SYSTEM, key, "%s%s%s", (LPSTR)ip,
                     (LPSTR)(f->desc[0] ? " " : ""), (LPSTR)f->desc);
        if (f->winDesc[0]) {
            s_fmt(key, sizeof(key), "IP[%d].Description", i);
            rec_addf(&m->sys, PG_SYSTEM, key, "%s (GetAdaptersInfo)",
                     (LPSTR)f->winDesc);
        }
        s_fmt(key, sizeof(key), "IP[%d].DHCP", i);
        if (f->dhcp > 0) {
            ip_text(text, sizeof(text), f->dhcpServer);
            rec_addf(&m->sys, PG_SYSTEM, key, "yes, server %s", (LPSTR)text);
        } else {
            rec_add(&m->sys, PG_SYSTEM, key,
                    f->dhcp == 0 ? "no" : "not known");
        }
        for (j = 0; j < f->nGw; j++) {
            s_fmt(key, sizeof(key), "IP[%d].Gateway", i);
            ip_text(text, sizeof(text), f->gw[j]);
            rec_add(&m->sys, PG_SYSTEM, key, text);
        }
    }
    if (nd->dnsSource != NULL)
        rec_add(&m->sys, PG_SYSTEM, "DNS.Source", nd->dnsSource);
    for (i = 0; i < nd->nDns; i++) {
        ip_text(text, sizeof(text), nd->dns[i]);
        rec_add(&m->sys, PG_SYSTEM, "DNS.Server", text);
    }
}

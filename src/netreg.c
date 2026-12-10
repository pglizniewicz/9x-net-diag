/*
 * Windows 9x registry: network adapters, network components and their
 * bindings, TCP/IP settings, workgroup. See netreg.h.
 *
 * An adapter is an HKLM\Enum\<enumerator>\<device>\<instance> key with
 * Class=Net; its Bindings subkey has one value per bound protocol
 * ("MSTCP\0001"), which names an HKLM\Enum\Network\MSTCP\0001 key; that
 * key's Bindings name the clients and services ("VREDIR\0000"). The
 * Driver value of each key names its class key below
 * System\CurrentControlSet\Services\Class. Checked on Windows 98 SE with
 * a Realtek RTL8029 (docs/VERIFY.md item 1).
 */
#include "netreg.h"
#include "reg.h"
#include "cmalloc.h"
#include "nbt.h"

#define CLASS_ROOT  "System\\CurrentControlSet\\Services\\Class\\"
#define CM_MAX      256

typedef struct {
    char  hwkey[160];
    char  cmKey[16];
    DWORD status;
    DWORD problem;
} CmNode;

static CmNode s_cm[CM_MAX];
static int s_nCm;

int nd_comp(const NetData *nd, const char *id)
{
    int i;

    for (i = 0; i < nd->nComp; i++)
        if (s_eqi(nd->comp[i].id, id))
            return i;
    return -1;
}

int nd_is(const char *id, const char *component)
{
    int n = s_len(component);

    return s_starti(id, component) && id[n] == '\\';
}

/* Value names of the Bindings subkey of k. */
static int read_bindings(HKEY k, char bind[][ND_ID], int cap)
{
    char name[RG_NAME];
    HKEY b;
    DWORD i;
    int n = 0;

    if (reg_open(k, "Bindings", &b) != ERROR_SUCCESS)
        return 0;
    for (i = 0; n < cap && reg_value_name(b, i, name, sizeof(name)); i++)
        s_cpy(bind[n++], name, ND_ID);
    RegCloseKey(b);
    return n;
}

/* Comma-separated addresses ("10.0.0.1,10.0.0.2") into list. */
static int parse_ip_list(const char *s, DWORD *list, int cap)
{
    char item[32];
    int i, n = 0;
    DWORD ip;

    for (i = 0; n < cap && s_item(item, sizeof(item), s, i); i++)
        if (ip_parse(item, &ip) && ip != 0)
            list[n++] = ip;
    return n;
}

static DWORD parse_hex(const char *s)
{
    DWORD v = 0;
    char c;

    for (; (c = *s) != 0; s++) {
        if (c >= '0' && c <= '9')
            v = (v << 4) | (DWORD)(c - '0');
        else if (c >= 'A' && c <= 'F')
            v = (v << 4) | (DWORD)(c - 'A' + 10);
        else if (c >= 'a' && c <= 'f')
            v = (v << 4) | (DWORD)(c - 'a' + 10);
        else
            break;
    }
    return v;
}

static void config_manager(NetData *nd)
{
    char name[RG_NAME];
    HKEY cm, k;
    DWORD i;

    s_nCm = 0;
    if (reg_open(HKEY_DYN_DATA, "Config Manager\\Enum", &cm)
        != ERROR_SUCCESS)
        return;
    for (i = 0; s_nCm < CM_MAX && reg_subkey(cm, i, name, sizeof(name));
         i++) {
        if (reg_open(cm, name, &k) != ERROR_SUCCESS)
            continue;
        if (reg_sz(k, "HardWareKey", s_cm[s_nCm].hwkey,
                   sizeof(s_cm[s_nCm].hwkey))) {
            s_cpy(s_cm[s_nCm].cmKey, name, sizeof(s_cm[s_nCm].cmKey));
            reg_dword(k, "Status", &s_cm[s_nCm].status);
            reg_dword(k, "Problem", &s_cm[s_nCm].problem);
            s_nCm++;
        }
        RegCloseKey(k);
    }
    RegCloseKey(cm);
    /* Windows 9x always lists the system devices there; Wine has the key
     * without entries */
    nd->cmRead = s_nCm > 0;
}

static const FlagName s_dnFlags[] = {
    { 0x00000001, "ROOT_ENUMERATED" },
    { 0x00000002, "DRIVER_LOADED" },
    { 0x00000004, "ENUM_LOADED" },
    { 0x00000008, "STARTED" },
    { 0x00000010, "MANUAL" },
    { 0x00000020, "NEED_TO_ENUM" },
    { 0x00000040, "NOT_FIRST_TIME" },
    { 0x00000080, "HARDWARE_ENUM" },
    { 0x00000100, "LIAR" },
    { 0x00000200, "HAS_MARK" },
    { 0x00000400, "HAS_PROBLEM" },
    { 0x00000800, "FILTERED" },
    { 0x00001000, "MOVED" },
    { 0x00002000, "DISABLEABLE" },
    { 0x00004000, "REMOVABLE" },
    { 0x00008000, "PRIVATE_PROBLEM" },
    { 0x00010000, "MF_PARENT" },
    { 0x00020000, "MF_CHILD" },
    { 0x00040000, "WILL_BE_REMOVED" },
    { 0, NULL }
};

/* CM_PROB_* of configmg.h (Windows 95 DDK). */
const char *nr_problem_text(DWORD problem)
{
    static const char *const text[] = {
        "no problem",
        "not configured",
        "device loader failed",
        "out of memory",
        "entry is of the wrong type",
        "lacked an arbitrator",
        "boot configuration conflict",
        "filter failed",
        "device loader not found",
        "invalid data",
        "failed to start",
        "device failed (liar)",
        "resource conflict",
        "not verified",
        "restart needed",
        "re-enumeration",
        "partial logical configuration",
        "unknown resource",
        "reinstall needed",
        "registry problem",
        "VxD loader problem",
        "will be removed",
        "disabled",
        "device loader not ready",
        "device not there",
        "moved",
        "too early",
        "no valid logical configuration"
    };
    if (problem < SI_COUNTOF(text))
        return text[problem];
    return "unknown problem";
}

/* The TCP/IP settings of an adapter: those of the NetTrans class key of
 * its MSTCP binding. */
static void adapter_tcpip(NetData *nd, NdAdapter *a)
{
    char path[RG_PATH], buf[256];
    const NdComp *c;
    HKEY k;
    DWORD ip;

    if (a->tcp < 0)
        return;
    c = &nd->comp[a->tcp];
    a->dhcp = 1;
    s_fmt(path, sizeof(path), CLASS_ROOT "%s", (LPSTR)c->driver);
    if (c->driver[0] == 0 || reg_open(HKEY_LOCAL_MACHINE, path, &k)
                             != ERROR_SUCCESS)
        return;
    if (reg_sz(k, "IPAddress", buf, sizeof(buf)) && ip_parse(buf, &ip)
        && ip != 0) {
        a->dhcp = 0;
        a->cfgIp = ip;
        if (reg_sz(k, "IPMask", buf, sizeof(buf)))
            ip_parse(buf, &a->cfgMask);
    }
    if (reg_sz(k, "DefaultGateway", buf, sizeof(buf)))
        a->nGw = parse_ip_list(buf, a->gw, ND_MAX_SRV);
    if (reg_sz(k, "NameServer1", buf, sizeof(buf)))
        a->nWins += parse_ip_list(buf, a->wins + a->nWins,
                                  ND_MAX_SRV - a->nWins);
    if (reg_sz(k, "NameServer2", buf, sizeof(buf)))
        a->nWins += parse_ip_list(buf, a->wins + a->nWins,
                                  ND_MAX_SRV - a->nWins);
    RegCloseKey(k);
}

static int is_virtual(const NdAdapter *a)
{
    /* *PNP8387 = Dial-Up Adapter (also the VPN one of Windows 98);
     * pppmac.vxd is its driver. */
    return s_findi(a->hwid, "*PNP8387") != NULL
        || s_findi(a->vxds, "pppmac") != NULL;
}

static void add_adapter(NetData *nd, HKEY k, const char *path)
{
    char cpath[RG_PATH];
    NdAdapter *a;
    HKEY ck, cs;
    int i;

    if (nd->nAd == ND_MAX_AD)
        return;
    a = &nd->ad[nd->nAd++];
    mem_zero(a, sizeof(*a));
    a->tcp = -1;
    s_cpy(a->enumPath, path, sizeof(a->enumPath));
    reg_sz(k, "DeviceDesc", a->desc, sizeof(a->desc));
    reg_sz(k, "HardwareID", a->hwid, sizeof(a->hwid));
    reg_sz(k, "Driver", a->driver, sizeof(a->driver));
    reg_dword(k, "ConfigFlags", &a->configFlags);
    a->nBind = read_bindings(k, a->bind, ND_MAX_BIND);
    if (a->driver[0]) {
        s_fmt(cpath, sizeof(cpath), CLASS_ROOT "%s", (LPSTR)a->driver);
        if (reg_open(HKEY_LOCAL_MACHINE, cpath, &ck) == ERROR_SUCCESS) {
            reg_sz(ck, "DeviceVxDs", a->vxds, sizeof(a->vxds));
            RegCloseKey(ck);
        }
    }
    s_fmt(cpath, sizeof(cpath), "Enum\\%s", (LPSTR)path);
    if (reg_open(HKEY_CURRENT_CONFIG, cpath, &cs) == ERROR_SUCCESS) {
        reg_dword(cs, "CSConfigFlags", &a->csConfigFlags);
        RegCloseKey(cs);
    }
    a->isVirtual = is_virtual(a);
    for (i = 0; i < s_nCm; i++) {
        if (s_eqi(s_cm[i].hwkey, path)) {
            a->present = 1;
            a->devnode = parse_hex(s_cm[i].cmKey);
            a->status = s_cm[i].status;
            a->problem = s_cm[i].problem;
            break;
        }
    }
    if (a->desc[0] == 0)
        s_cpy(a->desc, path, sizeof(a->desc));
}

/* HKLM\Enum\<enumerator>\<device>\<instance> with Class=Net. */
static void find_adapters(NetData *nd)
{
    char n1[RG_NAME], n2[RG_NAME], n3[RG_NAME], cls[64], path[160];
    HKEY e, k1, k2, k3;
    DWORD i, j, l;

    if (reg_open(HKEY_LOCAL_MACHINE, "Enum", &e) != ERROR_SUCCESS)
        return;
    nd->enumRead = 1;
    for (i = 0; reg_subkey(e, i, n1, sizeof(n1)); i++) {
        if (s_eqi(n1, "Network") || reg_open(e, n1, &k1) != ERROR_SUCCESS)
            continue;
        for (j = 0; reg_subkey(k1, j, n2, sizeof(n2)); j++) {
            if (reg_open(k1, n2, &k2) != ERROR_SUCCESS)
                continue;
            for (l = 0; reg_subkey(k2, l, n3, sizeof(n3)); l++) {
                if (reg_open(k2, n3, &k3) != ERROR_SUCCESS)
                    continue;
                if (reg_sz(k3, "Class", cls, sizeof(cls))
                    && s_eqi(cls, "Net")) {
                    s_fmt(path, sizeof(path), "%s\\%s\\%s", (LPSTR)n1,
                          (LPSTR)n2, (LPSTR)n3);
                    add_adapter(nd, k3, path);
                }
                RegCloseKey(k3);
            }
            RegCloseKey(k2);
        }
        RegCloseKey(k1);
    }
    RegCloseKey(e);
}

/* HKLM\Enum\Network\<component>\<instance>. */
static void find_components(NetData *nd)
{
    char n1[RG_NAME], n2[RG_NAME];
    HKEY e, k1, k2;
    NdComp *c;
    DWORD i, j;

    if (reg_open(HKEY_LOCAL_MACHINE, "Enum\\Network", &e) != ERROR_SUCCESS)
        return;
    for (i = 0; reg_subkey(e, i, n1, sizeof(n1)); i++) {
        if (reg_open(e, n1, &k1) != ERROR_SUCCESS)
            continue;
        for (j = 0; nd->nComp < ND_MAX_COMP
                    && reg_subkey(k1, j, n2, sizeof(n2)); j++) {
            if (reg_open(k1, n2, &k2) != ERROR_SUCCESS)
                continue;
            c = &nd->comp[nd->nComp++];
            mem_zero(c, sizeof(*c));
            s_fmt(c->id, sizeof(c->id), "%s\\%s", (LPSTR)n1, (LPSTR)n2);
            reg_sz(k2, "Class", c->cls, sizeof(c->cls));
            reg_sz(k2, "DeviceDesc", c->desc, sizeof(c->desc));
            reg_sz(k2, "Driver", c->driver, sizeof(c->driver));
            c->nBind = read_bindings(k2, c->bind, ND_MAX_BIND);
            if (c->desc[0] == 0)
                s_cpy(c->desc, c->id, sizeof(c->desc));
            RegCloseKey(k2);
        }
        RegCloseKey(k1);
    }
    RegCloseKey(e);
}

static void read_settings(NetData *nd, Record *sys)
{
    char buf[256], path[RG_PATH];
    HKEY k;

    if (reg_open(HKEY_LOCAL_MACHINE,
                 "System\\CurrentControlSet\\Services\\VxD\\VNETSUP", &k)
        == ERROR_SUCCESS) {
        reg_sz(k, "ComputerName", nd->computer, sizeof(nd->computer));
        reg_sz(k, "Workgroup", nd->workgroup, sizeof(nd->workgroup));
        s_fmt(path, sizeof(path), "%s\\System\\CurrentControlSet\\Services"
              "\\VxD\\VNETSUP", (LPSTR)RG_HKLM);
        reg_dump(k, path, sys, PG_SYSTEM, "VNETSUP.");
        RegCloseKey(k);
    }
    if (reg_open(HKEY_LOCAL_MACHINE,
                 "System\\CurrentControlSet\\Services\\VxD\\MSTCP", &k)
        == ERROR_SUCCESS) {
        if (reg_sz(k, "EnableDNS", buf, sizeof(buf)))
            nd->enableDns = buf[0] == '1';
        if (reg_sz(k, "NameServer", buf, sizeof(buf))) {
            nd->nDns = parse_ip_list(buf, nd->dns, ND_MAX_SRV);
            if (nd->nDns > 0)
                nd->dnsSource = "MSTCP NameServer (TCP/IP settings)";
        }
        s_fmt(path, sizeof(path), "%s\\System\\CurrentControlSet\\Services"
              "\\VxD\\MSTCP", (LPSTR)RG_HKLM);
        reg_dump(k, path, sys, PG_SYSTEM, "MSTCP.");
        RegCloseKey(k);
    }
    if (reg_open(HKEY_LOCAL_MACHINE, "Network\\Logon", &k)
        == ERROR_SUCCESS) {
        reg_sz(k, "PrimaryProvider", nd->primaryLogon,
               sizeof(nd->primaryLogon));
        s_fmt(path, sizeof(path), "%s\\Network\\Logon", (LPSTR)RG_HKLM);
        reg_dump(k, path, sys, PG_SYSTEM, "Logon.");
        RegCloseKey(k);
    }
}

/* Rows of the General, Driver and Bindings pages of an adapter or
 * component node. */
static void node_rows(Node *n, const char *enumPath, const char *driver,
                      char bind[][ND_ID], int nBind)
{
    char path[RG_PATH], key[32];
    HKEY k;
    int i;

    s_fmt(path, sizeof(path), "%s\\Enum\\%s", (LPSTR)RG_HKLM,
          (LPSTR)enumPath);
    if (reg_open(HKEY_LOCAL_MACHINE, path + s_len(RG_HKLM) + 1, &k)
        == ERROR_SUCCESS) {
        reg_dump(k, path, &n->rec, PG_GENERAL, "Enum.");
        RegCloseKey(k);
    }
    if (driver[0]) {
        s_fmt(path, sizeof(path), "%s\\" CLASS_ROOT "%s", (LPSTR)RG_HKLM,
              (LPSTR)driver);
        if (reg_open(HKEY_LOCAL_MACHINE, path + s_len(RG_HKLM) + 1, &k)
            == ERROR_SUCCESS) {
            reg_dump(k, path, &n->rec, PG_DRIVER, "");
            RegCloseKey(k);
        } else {
            rec_addna(&n->rec, PG_DRIVER, "ClassKey", "class key missing");
        }
    } else {
        rec_addna(&n->rec, PG_DRIVER, "ClassKey", "no Driver value");
    }
    if (nBind == 0)
        rec_add(&n->rec, PG_BINDINGS, "Bindings", "none");
    s_fmt(path, sizeof(path), "%s\\Enum\\%s\\Bindings", (LPSTR)RG_HKLM,
          (LPSTR)enumPath);
    for (i = 0; i < nBind; i++) {
        s_fmt(key, sizeof(key), "Binding[%d]", i);
        rec_add(&n->rec, PG_BINDINGS, key, bind[i]);
        rec_setsrc(&n->rec, RS_SZ, path, bind[i]);
    }
}

static int comp_kind(const NdComp *c)
{
    if (s_eqi(c->cls, "NetTrans"))
        return NK_PROTOCOL;
    if (s_eqi(c->cls, "NetClient"))
        return NK_CLIENT;
    return NK_SERVICE;
}

/* Nodes of the components that 'bind' names, below parent. */
static void add_bound(NetData *nd, Node *parent, char bind[][ND_ID],
                      int nBind, int depth)
{
    char epath[160];
    NdComp *c;
    Node *n;
    int i, ci;

    for (i = 0; i < nBind && depth < 4; i++) {
        ci = nd_comp(nd, bind[i]);
        if (ci < 0) {
            n = node_new(parent, NK_SERVICE, bind[i], bind[i]);
            if (n != NULL)
                rec_addna(&n->rec, PG_GENERAL, "Enum",
                          "no HKLM\\Enum\\Network key of this name");
            continue;
        }
        c = &nd->comp[ci];
        c->bound = 1;
        n = node_new(parent, comp_kind(c), c->id, c->desc);
        if (n == NULL)
            continue;
        s_cpy(n->enumKey, c->id, sizeof(n->enumKey));
        s_fmt(epath, sizeof(epath), "Network\\%s", (LPSTR)c->id);
        node_rows(n, epath, c->driver, c->bind, c->nBind);
        add_bound(nd, n, c->bind, c->nBind, depth + 1);
    }
}

static void adapter_rows(const NetData *nd, NdAdapter *a, Node *n)
{
    char path[RG_PATH], text[160];
    int i;

    node_rows(n, a->enumPath, a->driver, a->bind, a->nBind);
    rec_add(&n->rec, PG_GENERAL, "Type", a->isVirtual
            ? "virtual (Dial-Up Adapter)" : "network card");
    if (a->configFlags & 1)
        rec_add(&n->rec, PG_GENERAL, "Disabled",
                "yes (ConfigFlags bit 0)");
    if (a->csConfigFlags & 1)
        rec_add(&n->rec, PG_GENERAL, "Disabled",
                "yes in the current hardware profile (CSConfigFlags)");
    if (a->present) {
        for (i = 0; i < s_nCm && !s_eqi(s_cm[i].hwkey, a->enumPath); i++)
            ;
        s_fmt(path, sizeof(path), "%s\\%s", (LPSTR)RG_CMENUM,
              (LPSTR)(i < s_nCm ? s_cm[i].cmKey : ""));
        rec_add(&n->rec, PG_GENERAL, "Devnode",
                i < s_nCm ? s_cm[i].cmKey : "?");
        rec_setsrc(&n->rec, RS_KEY, path, NULL);
        rec_addflags(&n->rec, PG_GENERAL, "CM.Status", a->status,
                     s_dnFlags);
        rec_setsrc(&n->rec, RS_BIN, path, "Status");
        rec_addf(&n->rec, PG_GENERAL, "CM.Problem", "%lu (%s)", a->problem,
                 (LPSTR)nr_problem_text(a->problem));
        rec_setsrc(&n->rec, RS_BIN, path, "Problem");
    } else if (nd->cmRead) {
        n->absent = 1;
        rec_addna(&n->rec, PG_GENERAL, "Devnode",
                  "not in Config Manager\\Enum: device not present");
    } else {
        rec_addna(&n->rec, PG_GENERAL, "Devnode",
                  "Config Manager\\Enum not read");
    }
    if (a->tcp >= 0) {
        rec_add(&n->rec, PG_TCPIP, "Binding", nd->comp[a->tcp].id);
        rec_add(&n->rec, PG_TCPIP, "Config.Mode",
                a->dhcp ? "DHCP" : "static address");
        if (!a->dhcp) {
            ip_text(text, sizeof(text), a->cfgIp);
            rec_add(&n->rec, PG_TCPIP, "Config.IPAddress", text);
            ip_text(text, sizeof(text), a->cfgMask);
            rec_add(&n->rec, PG_TCPIP, "Config.IPMask", text);
        }
        for (i = 0; i < a->nGw; i++) {
            ip_text(text, sizeof(text), a->gw[i]);
            rec_add(&n->rec, PG_TCPIP, "Config.DefaultGateway", text);
        }
        for (i = 0; i < a->nWins; i++) {
            ip_text(text, sizeof(text), a->wins[i]);
            rec_add(&n->rec, PG_TCPIP, "Config.WINS", text);
        }
    }
}

int nr_adapter_ok(const NetData *nd, const NdAdapter *a)
{
    return (a->present || !nd->cmRead) && a->problem == 0
        && !(a->configFlags & 1) && !(a->csConfigFlags & 1);
}

void netreg_collect(NetData *nd, Model *m)
{
    Node *n, *other = NULL;
    NdAdapter *a;
    int i, j, ci;

    config_manager(nd);
    find_components(nd);
    find_adapters(nd);
    read_settings(nd, &m->sys);
    rec_addf(&m->sys, PG_SYSTEM, "Registry.Adapters", "%d", nd->nAd);
    rec_addf(&m->sys, PG_SYSTEM, "Registry.Components", "%d", nd->nComp);
    if (nd->cmRead)
        rec_addf(&m->sys, PG_SYSTEM, "Registry.ConfigManager",
                 "%d devnodes", s_nCm);
    else
        rec_add(&m->sys, PG_SYSTEM, "Registry.ConfigManager",
                "n/a (no devnodes in HKEY_DYN_DATA\\Config Manager\\Enum)");

    /* the real cards first, then the virtual adapters */
    for (j = 0; j < 2; j++) {
        for (i = 0; i < nd->nAd; i++) {
            a = &nd->ad[i];
            if (a->isVirtual != j)
                continue;
            for (ci = 0; ci < a->nBind && a->tcp < 0; ci++)
                if (nd_is(a->bind[ci], "MSTCP"))
                    a->tcp = nd_comp(nd, a->bind[ci]);
            adapter_tcpip(nd, a);
            n = node_new(m->root, NK_ADAPTER, a->enumPath, a->desc);
            if (n == NULL)
                continue;
            a->node = n;
            s_cpy(n->enumKey, a->enumPath, sizeof(n->enumKey));
            n->isVirtual = a->isVirtual;
            adapter_rows(nd, a, n);
            add_bound(nd, n, a->bind, a->nBind, 0);
        }
    }
    /* components that nothing binds: clients and services bound only
     * through an unlisted protocol, or protocols without an adapter */
    for (i = 0; i < nd->nComp; i++) {
        if (nd->comp[i].bound)
            continue;
        for (j = 0; j < nd->nComp; j++)
            for (ci = 0; ci < nd->comp[j].nBind; ci++)
                if (s_eqi(nd->comp[j].bind[ci], nd->comp[i].id))
                    nd->comp[i].bound = 1;
        if (nd->comp[i].bound)
            continue;
        if (other == NULL)
            other = node_new(m->root, NK_GROUP, "Not bound to an adapter",
                             "Not bound to an adapter");
        if (other == NULL)
            break;
        n = node_new(other, comp_kind(&nd->comp[i]), nd->comp[i].id,
                     nd->comp[i].desc);
        if (n != NULL) {
            char epath[160];
            s_fmt(epath, sizeof(epath), "Network\\%s",
                  (LPSTR)nd->comp[i].id);
            s_cpy(n->enumKey, nd->comp[i].id, sizeof(n->enumKey));
            node_rows(n, epath, nd->comp[i].driver, nd->comp[i].bind,
                      nd->comp[i].nBind);
        }
    }
}

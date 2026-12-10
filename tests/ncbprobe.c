/*
 * NetBIOS (NCB) probe (not shipped).
 *
 *   ncbprobe <outfile> [WORKGROUP]
 *
 * Calls Netbios of NETAPI32.DLL and writes what each LANA (one per
 * NetBIOS transport: NetBIOS over TCP/IP, NetBEUI, NetBIOS over IPX)
 * reports: NCBENUM, NCBASTAT of "*" (the local name table and the
 * adapter status header; NCBRESET first only when the LANA asks for it) and NCBASTAT of WORKGROUP<1D> (the master
 * browser of the workgroup on that transport). It shows on which
 * transports this computer or another one is the master browser, and
 * which fields tell the transports apart.
 */
#include <windows.h>
#include <nb30.h>

typedef UCHAR (APIENTRY *NetbiosFn)(PNCB);

typedef struct {
    ADAPTER_STATUS st;
    NAME_BUFFER    names[64];
} AStat;

static HANDLE g_out;
static NetbiosFn g_nb;

static void out(const char *fmt, ...)
{
    char buf[1100];
    DWORD n;
    va_list ap;
    va_start(ap, fmt);
    wvsprintfA(buf, fmt, ap);
    va_end(ap);
    WriteFile(g_out, buf, lstrlenA(buf), &n, NULL);
}

static UCHAR run(NCB *n)
{
    UCHAR r = g_nb(n);
    return r != NRC_GOODRET ? r : n->ncb_retcode;
}

static void set_name(UCHAR *dst, const char *name, UCHAR suffix)
{
    int i;
    for (i = 0; i < NCBNAMSZ; i++)
        dst[i] = ' ';
    for (i = 0; i < NCBNAMSZ - 1 && name[i]; i++)
        dst[i] = (UCHAR)(name[i] >= 'a' && name[i] <= 'z'
                         ? name[i] - 'a' + 'A' : name[i]);
    dst[NCBNAMSZ - 1] = suffix;
}

static void dump_astat(const AStat *a, WORD len)
{
    const ADAPTER_STATUS *s = &a->st;
    char nm[NCBNAMSZ];
    int i, j, n;

    out("    bytes %u, adapter %02X-%02X-%02X-%02X-%02X-%02X, "
        "rev %u.%u, type 0x%02X\r\n", len,
        s->adapter_address[0], s->adapter_address[1],
        s->adapter_address[2], s->adapter_address[3],
        s->adapter_address[4], s->adapter_address[5],
        s->rev_major, s->rev_minor, s->adapter_type);
    out("    duration %u, max_dgram %u, max_cfg_sess %u, max_sess %u, "
        "max_sess_pkt %u, pending_sess %u, free_ncbs %u, max_ncbs %u\r\n",
        s->duration, s->max_dgram_size, s->max_cfg_sess, s->max_sess,
        s->max_sess_pkt_size, s->pending_sess, s->free_ncbs, s->max_ncbs);
    out("    frmr %u, t1 %u, ti %u, xmit_abort %u, xmit_ok %u, "
        "recv_ok %u, recv_crc %u\r\n", s->frmr_recv, s->t1_timeouts,
        s->ti_timeouts, s->xmit_aborts, (unsigned)s->xmit_success,
        (unsigned)s->recv_success, s->recv_buff_unavail);
    n = s->name_count;
    if (n > 64)
        n = 64;
    for (i = 0; i < n; i++) {
        for (j = 0; j < NCBNAMSZ - 1; j++)
            nm[j] = (char)a->names[i].name[j];
        nm[NCBNAMSZ - 1] = '\0';
        for (j = NCBNAMSZ - 2; j >= 0 && nm[j] == ' '; j--)
            nm[j] = '\0';
        out("    name %-15s<%02X> num %u flags 0x%02X %s\r\n", nm,
            a->names[i].name[NCBNAMSZ - 1], a->names[i].name_num,
            a->names[i].name_flags,
            (a->names[i].name_flags & GROUP_NAME) ? "group" : "unique");
    }
}

static UCHAR astat(UCHAR lana, const char *name, UCHAR suffix)
{
    static AStat a;
    NCB n;
    UCHAR r;
    DWORD t0;

    ZeroMemory(&n, sizeof(n));
    ZeroMemory(&a, sizeof(a));
    n.ncb_command = NCBASTAT;
    n.ncb_lana_num = lana;
    if (name[0] == '*' && name[1] == '\0') {
        n.ncb_callname[0] = '*';
        for (r = 1; r < NCBNAMSZ; r++)
            n.ncb_callname[r] = ' ';
    } else {
        set_name(n.ncb_callname, name, suffix);
    }
    n.ncb_buffer = (PUCHAR)&a;
    n.ncb_length = sizeof(a);
    t0 = GetTickCount();
    r = run(&n);
    out("  NCBASTAT %s<%02X>: 0x%02X after %lu ms\r\n", name, suffix, r,
        GetTickCount() - t0);
    if (r == NRC_GOODRET || r == NRC_INCOMP)
        dump_astat(&a, n.ncb_length);
    return r;
}

/* LANA numbers set in the registry (Lanabase of the transport VxD). */
static void lanabase(void)
{
    static const char *const vxd[] = { "MSTCP", "NETBEUI", "NWNBLINK",
                                       "VNBT", "NWLINK" };
    char key[96];
    BYTE data[64];
    DWORD type, size;
    HKEY h;
    int i;

    for (i = 0; i < (int)(sizeof(vxd) / sizeof(vxd[0])); i++) {
        wsprintfA(key, "System\\CurrentControlSet\\Services\\VxD\\%s",
                  vxd[i]);
        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, key, 0, KEY_READ, &h)
            != ERROR_SUCCESS) {
            out("%s: no key\r\n", vxd[i]);
            continue;
        }
        size = sizeof(data) - 1;
        if (RegQueryValueExA(h, "Lanabase", NULL, &type, data, &size)
            != ERROR_SUCCESS) {
            out("%s: no Lanabase\r\n", vxd[i]);
        } else if (type == REG_SZ) {
            data[size] = 0;
            out("%s: Lanabase \"%s\"\r\n", vxd[i], (char *)data);
        } else {
            out("%s: Lanabase type %lu, %lu bytes, first 0x%02X\r\n",
                vxd[i], type, size, size ? data[0] : 0);
        }
        RegCloseKey(h);
    }
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static char defName[] = "NCBPROBE.TXT";
    static char defGroup[] = "WORKGROUP";
    HMODULE dll;
    LANA_ENUM le;
    NCB n;
    UCHAR r, lanas[MAX_LANA + 1];
    char *file = cmd, *group = defGroup, *p;
    int i, count = 0;

    (void)inst; (void)prev; (void)show;
    while (*file == ' ')
        file++;
    for (p = file; *p && *p != ' '; p++)
        ;
    if (*p == ' ') {
        *p++ = '\0';
        while (*p == ' ')
            p++;
        if (*p)
            group = p;
    }
    if (*file == '\0')
        file = defName;
    g_out = CreateFileA(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_out == INVALID_HANDLE_VALUE)
        return 1;
    dll = LoadLibraryA("NETAPI32.DLL");
    g_nb = dll ? (NetbiosFn)(void (*)(void))GetProcAddress(dll, "Netbios")
               : NULL;
    if (g_nb == NULL) {
        out("Netbios: not found (%lu)\r\n", GetLastError());
        CloseHandle(g_out);
        return 1;
    }
    out("workgroup %s\r\n", group);
    lanabase();

    ZeroMemory(&n, sizeof(n));
    ZeroMemory(&le, sizeof(le));
    n.ncb_command = NCBENUM;
    n.ncb_buffer = (PUCHAR)&le;
    n.ncb_length = sizeof(le);
    r = run(&n);
    out("NCBENUM: 0x%02X, %u LANAs:", r, r == NRC_GOODRET ? le.length : 0);
    if (r == NRC_GOODRET) {
        for (i = 0; i < le.length; i++) {
            out(" %u", le.lana[i]);
            lanas[count++] = le.lana[i];
        }
    } else {
        for (i = 0; i < 8; i++)
            lanas[count++] = (UCHAR)i;
        out(" (trying 0-7)");
    }
    out("\r\n");

    for (i = 0; i < count; i++) {
        out("LANA %u\r\n", lanas[i]);
        /* NCBRESET only when the LANA needs it: on DOS it resets the
         * whole adapter, names included. */
        if (astat(lanas[i], "*", ' ') == NRC_ENVNOTDEF) {
            ZeroMemory(&n, sizeof(n));
            n.ncb_command = NCBRESET;
            n.ncb_lana_num = lanas[i];
            r = run(&n);
            out("  NCBRESET: 0x%02X\r\n", r);
            if (r != NRC_GOODRET)
                continue;
            astat(lanas[i], "*", ' ');
        }
        astat(lanas[i], group, 0x1D);
    }
    FreeLibrary(dll);
    CloseHandle(g_out);
    return 0;
}

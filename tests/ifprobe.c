/*
 * Adapter description probe (not shipped).
 *
 *   ifprobe <outfile>
 *
 * Writes what IPHLPAPI.DLL returns as the description of each adapter,
 * byte by byte: the Description field of GetAdaptersInfo up to its first
 * NUL and the bytes after it, and dwDescrLen with bDescr of GetIfTable.
 * It shows whether Windows itself shortens a description or the copy in
 * NetDiag does.
 */
#include <windows.h>
#include <iptypes.h>
#include <iprtrmib.h>

typedef DWORD (WINAPI *GetAdaptersInfoFn)(PIP_ADAPTER_INFO, PULONG);
typedef DWORD (WINAPI *GetIfTableFn)(PMIB_IFTABLE, PULONG, BOOL);

static HANDLE g_out;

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

/* n bytes as hex, 16 to a line */
static void hex(const BYTE *p, int n)
{
    int i;
    for (i = 0; i < n; i++)
        out("%02X%s", p[i], (i % 16 == 15 || i == n - 1) ? "\r\n    " : " ");
    out("\r\n");
}

static int strnlen_(const char *s, int cap)
{
    int i = 0;
    while (i < cap && s[i])
        i++;
    return i;
}

static void adapters(HMODULE dll)
{
    GetAdaptersInfoFn gai;
    IP_ADAPTER_INFO *info, *a;
    ULONG len = 0;
    DWORD r;
    int n;

    gai = (GetAdaptersInfoFn)GetProcAddress(dll, "GetAdaptersInfo");
    if (gai == NULL) {
        out("GetAdaptersInfo: not exported\r\n");
        return;
    }
    r = gai(NULL, &len);
    out("GetAdaptersInfo(NULL): %lu, len %lu, sizeof(IP_ADAPTER_INFO) %u\r\n",
        r, len, (unsigned)sizeof(IP_ADAPTER_INFO));
    if (len == 0 || len > 65536)
        return;
    info = (IP_ADAPTER_INFO *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                                        len);
    if (info == NULL)
        return;
    r = gai(info, &len);
    out("GetAdaptersInfo: %lu\r\n", r);
    if (r == ERROR_SUCCESS) {
        for (a = info; a != NULL; a = a->Next) {
            n = strnlen_(a->Description, sizeof(a->Description));
            out("Adapter index %lu type %u name \"%s\"\r\n", a->Index,
                a->Type, a->AdapterName);
            out("  Description (%d chars): \"%s\"\r\n", n, a->Description);
            out("  Description bytes 0..63:\r\n    ");
            hex((const BYTE *)a->Description, 64);
        }
    }
    HeapFree(GetProcessHeap(), 0, info);
}

static void iftable(HMODULE dll)
{
    GetIfTableFn git;
    MIB_IFTABLE *t;
    ULONG len = 0;
    DWORD r, i, d;

    git = (GetIfTableFn)GetProcAddress(dll, "GetIfTable");
    if (git == NULL) {
        out("GetIfTable: not exported\r\n");
        return;
    }
    r = git(NULL, &len, FALSE);
    out("GetIfTable(NULL): %lu, len %lu\r\n", r, len);
    if (len == 0 || len > 65536)
        return;
    t = (MIB_IFTABLE *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, len);
    if (t == NULL)
        return;
    r = git(t, &len, FALSE);
    out("GetIfTable: %lu, %lu rows\r\n", r, r == NO_ERROR ? t->dwNumEntries : 0);
    if (r == NO_ERROR) {
        for (i = 0; i < t->dwNumEntries; i++) {
            MIB_IFROW *row = &t->table[i];
            d = row->dwDescrLen;
            out("If index %lu type %lu dwDescrLen %lu\r\n", row->dwIndex,
                row->dwType, d);
            if (d > MAXLEN_IFDESCR)
                d = MAXLEN_IFDESCR;
            out("  bDescr bytes 0..%lu:\r\n    ", d + 7 < MAXLEN_IFDESCR
                ? d + 7 : MAXLEN_IFDESCR - 1);
            hex(row->bDescr, (int)(d + 8 <= MAXLEN_IFDESCR ? d + 8
                                                         : MAXLEN_IFDESCR));
        }
    }
    HeapFree(GetProcessHeap(), 0, t);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static char defName[] = "IFPROBE.TXT";
    HMODULE dll;

    (void)inst; (void)prev; (void)show;
    while (*cmd == ' ')
        cmd++;
    if (*cmd == '\0')
        cmd = defName;
    g_out = CreateFileA(cmd, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);
    if (g_out == INVALID_HANDLE_VALUE)
        return 1;
    dll = LoadLibraryA("IPHLPAPI.DLL");
    if (dll == NULL) {
        out("IPHLPAPI.DLL: not loaded (%lu)\r\n", GetLastError());
    } else {
        adapters(dll);
        iftable(dll);
        FreeLibrary(dll);
    }
    CloseHandle(g_out);
    return 0;
}

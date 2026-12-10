/*
 * System information. See sysinfo.h.
 */
#include "sysinfo.h"
#include <winver.h>
#include <tlhelp32.h>

/* Toolhelp32 of kernel32: Windows 95 and 2000, not NT 4.0. */
typedef HANDLE (WINAPI *SiTh32Snapshot)(DWORD flags, DWORD pid);
typedef BOOL   (WINAPI *SiProcess32)(HANDLE snap, PROCESSENTRY32 *pe);

HINSTANCE g_hInst;
DWORD     g_platform;
BOOL      g_is9x;

static OSVERSIONINFOA s_osvi;
static BOOL           s_osviOk;

void sysinfo_init(void)
{
    mem_zero(&s_osvi, sizeof(s_osvi));
    s_osvi.dwOSVersionInfoSize = SI_OSVI_SIZE;
    s_osviOk = GetVersionExA(&s_osvi);
    g_platform = s_osviOk ? s_osvi.dwPlatformId : VER_PLATFORM_WIN32_NT;
    g_is9x = (g_platform == VER_PLATFORM_WIN32_WINDOWS);
}

/* Product name from the version numbers. On 9x the high word of
 * dwBuildNumber repeats major/minor, so only the low word is the build.
 * The OSR names follow the build numbers and CSD letters Microsoft
 * published for Windows 95 (950, 950 A, 950 B / 1111, 950 C / 1212+). */
static const char *os_name(const OSVERSIONINFOA *v)
{
    DWORD build = LOWORD(v->dwBuildNumber);
    const char *csd = v->szCSDVersion;

    while (*csd == ' ')
        csd++;
    if (v->dwPlatformId == VER_PLATFORM_WIN32s)
        return "Win32s";
    if (v->dwPlatformId == VER_PLATFORM_WIN32_WINDOWS) {
        if (v->dwMajorVersion == 4 && v->dwMinorVersion == 0) {
            if (*csd == 'C' || build >= 1212)
                return "Windows 95 OSR2.5";
            if (*csd == 'B' || build >= 1111)
                return "Windows 95 OSR2";
            if (*csd == 'A')
                return "Windows 95 OSR1";
            return "Windows 95";
        }
        if (v->dwMajorVersion == 4 && v->dwMinorVersion == 10)
            return build >= 2222 ? "Windows 98 SE" : "Windows 98";
        if (v->dwMajorVersion == 4 && v->dwMinorVersion == 90)
            return "Windows ME";
        return "Windows 9x (unknown)";
    }
    if (v->dwPlatformId == VER_PLATFORM_WIN32_NT) {
        if (v->dwMajorVersion == 4)
            return "Windows NT 4.0";
        if (v->dwMajorVersion == 5 && v->dwMinorVersion == 0)
            return "Windows 2000";
        if (v->dwMajorVersion == 5 && v->dwMinorVersion == 1)
            return "Windows XP";
        if (v->dwMajorVersion == 5 && v->dwMinorVersion == 2)
            return "Windows XP x64 / Server 2003";
        return "Windows NT (newer)";
    }
    return "unknown";
}

BOOL sysinfo_file_version_num(const char *path, DWORD *ms, DWORD *ls)
{
    VS_FIXEDFILEINFO *fi;
    DWORD size, handle = 0;
    UINT len = 0;
    void *data;
    BOOL ok;

    size = GetFileVersionInfoSizeA((LPSTR)path, &handle);
    data = size ? mem_alloc(size) : NULL;
    ok = data != NULL && GetFileVersionInfoA((LPSTR)path, handle, size, data)
      && VerQueryValueA(data, "\\", (void **)&fi, &len)
      && len >= sizeof(*fi);
    if (ok) {
        *ms = fi->dwFileVersionMS;
        *ls = fi->dwFileVersionLS;
    }
    mem_free(data);
    return ok;
}

BOOL sysinfo_file_version(const char *path, char *dst, int cap)
{
    DWORD ms, ls;

    if (!sysinfo_file_version_num(path, &ms, &ls))
        return FALSE;
    s_fmt(dst, cap, "%u.%02u.%02u.%04u", HIWORD(ms), LOWORD(ms),
          HIWORD(ls), LOWORD(ls));
    return TRUE;
}

/* File version of a file in the system directory. */
static void add_file_version(Record *sys, const char *name)
{
    char path[MAX_PATH], key[64], ver[48];
    int n;

    s_fmt(key, sizeof(key), "File.%s", (LPSTR)name);
    n = (int)GetSystemDirectoryA(path, sizeof(path));
    if (n <= 0 || n >= (int)sizeof(path) - 14) {
        rec_addna(sys, PG_SYSTEM, key, "no system directory");
        return;
    }
    s_cat(path, "\\", sizeof(path));
    s_cat(path, name, sizeof(path));
    if (GetFileAttributesA(path) == (DWORD)-1) {
        rec_addf(sys, PG_SYSTEM, key, "n/a (not found: %s)", (LPSTR)path);
        return;
    }
    if (!sysinfo_file_version(path, ver, sizeof(ver)))
        rec_addf(sys, PG_SYSTEM, key, "n/a (no version resource: %s)", (LPSTR)path);
    else
        rec_addf(sys, PG_SYSTEM, key, "%s (%s)", (LPSTR)ver, (LPSTR)path);
    rec_setsrc(sys, RS_FILE, path, NULL);
}

/* Processes=<n>, then Process.<i>: the processes at the start of NetDiag. On 9x szExeFile is the full path. */
static void add_processes(Record *sys)
{
    HMODULE k = GetModuleHandleA("kernel32.dll");
    SiTh32Snapshot snapshot;
    SiProcess32 first, next;
    PROCESSENTRY32 pe;
    Record list;
    char key[32];
    HANDLE h;
    BOOL ok;
    int n = 0;

    /* Through void (*)(void): FARPROC returns int, the snapshot a HANDLE
     * (gcc -Wcast-function-type). */
    snapshot = (SiTh32Snapshot)(void (*)(void))
               GetProcAddress(k, "CreateToolhelp32Snapshot");
    first = (SiProcess32)GetProcAddress(k, "Process32First");
    next = (SiProcess32)GetProcAddress(k, "Process32Next");
    if (snapshot == NULL || first == NULL || next == NULL) {
        rec_addna(sys, PG_SYSTEM, "Processes",
                  "no CreateToolhelp32Snapshot export");
        return;
    }
    h = snapshot(TH32CS_SNAPPROCESS, 0);
    if (h == INVALID_HANDLE_VALUE) {
        rec_addf(sys, PG_SYSTEM, "Processes",
                 "n/a (CreateToolhelp32Snapshot failed, error %lu)",
                 GetLastError());
        return;
    }
    rec_init(&list);
    mem_zero(&pe, sizeof(pe));
    pe.dwSize = sizeof(pe);
    for (ok = first(h, &pe); ok; ok = next(h, &pe)) {
        pe.szExeFile[sizeof(pe.szExeFile) - 1] = 0;
        s_fmt(key, sizeof(key), "Process.%d", ++n);
        rec_addf(&list, PG_SYSTEM, key,
                 "%s (PID 0x%08lX, parent 0x%08lX, threads %lu)",
                 (LPSTR)pe.szExeFile, pe.th32ProcessID,
                 pe.th32ParentProcessID, pe.cntThreads);
        pe.dwSize = sizeof(pe);
    }
    CloseHandle(h);
    rec_addu(sys, PG_SYSTEM, "Processes", (DWORD)n);
    rec_append(sys, &list);
    rec_free(&list);
}

void sysinfo_collect(Record *sys)
{
    char dir[MAX_PATH];

    if (!s_osviOk) {
        rec_addna(sys, PG_SYSTEM, "OS.Version", "GetVersionExA failed");
    } else {
        DWORD build = s_osvi.dwPlatformId == VER_PLATFORM_WIN32_NT
                    ? s_osvi.dwBuildNumber : LOWORD(s_osvi.dwBuildNumber);
        /* 9x pads the CSD letter with blanks (" A "); OS.Raw keeps them. */
        const char *csd = s_osvi.szCSDVersion;
        char csdTrim[sizeof(s_osvi.szCSDVersion)];
        while (*csd == ' ')
            csd++;
        s_cpy(csdTrim, csd, sizeof(csdTrim));
        s_trim(csdTrim);
        rec_addf(sys, PG_SYSTEM, "OS.Version", "%lu.%02lu.%lu%s%s (%s)",
                 s_osvi.dwMajorVersion, s_osvi.dwMinorVersion, build,
                 (LPSTR)(csdTrim[0] ? " " : ""),
                 (LPSTR)csdTrim, (LPSTR)os_name(&s_osvi));
        rec_addf(sys, PG_SYSTEM, "OS.Raw",
                 "platform=%lu major=%lu minor=%lu build=0x%08lX csd=\"%s\"",
                 s_osvi.dwPlatformId, s_osvi.dwMajorVersion,
                 s_osvi.dwMinorVersion, s_osvi.dwBuildNumber,
                 (LPSTR)s_osvi.szCSDVersion);
    }
    rec_add(sys, PG_SYSTEM, "OS.Family",
            g_is9x ? "Windows 9x" : "Windows NT (9x-specific sections n/a)");
    if (GetWindowsDirectoryA(dir, sizeof(dir)))
        rec_add(sys, PG_SYSTEM, "Dir.Windows", dir);
    if (GetSystemDirectoryA(dir, sizeof(dir)))
        rec_add(sys, PG_SYSTEM, "Dir.System", dir);
    /* the files of the network stack of Windows 9x: NDIS, TCP/IP,
     * NetBIOS over TCP/IP, the redirector and the network DLLs */
    add_file_version(sys, "ndis.vxd");
    add_file_version(sys, "vnetsup.vxd");
    add_file_version(sys, "vredir.vxd");
    add_file_version(sys, "vserver.vxd");
    add_file_version(sys, "vip.386");
    add_file_version(sys, "vtcp.386");
    add_file_version(sys, "vnbt.386");
    add_file_version(sys, "vdhcp.386");
    add_file_version(sys, "wsock.vxd");
    add_file_version(sys, "wsock32.dll");
    add_file_version(sys, "mpr.dll");
    add_file_version(sys, "msnp32.dll");
    add_file_version(sys, "iphlpapi.dll");
    add_file_version(sys, "icmp.dll");
    add_file_version(sys, "comctl32.dll");
    add_processes(sys);
}

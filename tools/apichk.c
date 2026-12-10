/*
 * apichk - checks tools/allowed-imports.txt against the DLLs of the
 * Windows installation it runs on.
 *
 * Copy APICHK.EXE and ALLOWED-IMPORTS.TXT (as ALLOWED.TXT, 8.3 name) into
 * one directory on the target machine and run APICHK.EXE. It writes
 * APICHK.OUT next to itself, one line per entry:
 *     kernel32!GetCommandLineW OK
 *     kernel32!Foo MISSING
 *     ole32!Bar NODLL
 * Feed the file back to the build with
 *     python3 -I tools/check_imports.py --verified apichk.out ...
 *
 * Built without the C runtime: its only static imports are kernel32
 * functions present in every Win32 version, so it starts even where
 * sndinfo.exe would be refused by the loader.
 */
#include <windows.h>

#define MAXDLL 16

static HANDLE s_out;

static void put(const char *s)
{
    DWORD n;
    WriteFile(s_out, s, lstrlenA(s), &n, NULL);
}

static void dir_of_exe(char *buf, int cap)
{
    int i, n = (int)GetModuleFileNameA(NULL, buf, cap);
    for (i = n - 1; i >= 0; i--) {
        if (buf[i] == '\\' || buf[i] == '/') {
            buf[i + 1] = 0;
            return;
        }
    }
    buf[0] = 0;
}

static void check_line(char *line, char dlls[MAXDLL][32], HMODULE mods[MAXDLL],
                       int *ndll)
{
    char *bang, *end, *p;
    char dll[32];
    HMODULE h = NULL;
    int i;

    for (p = line; *p == ' ' || *p == '\t'; p++)
        ;
    if (*p == '#' || *p == 0)
        return;
    for (end = p; *end && *end != ' ' && *end != '\t' && *end != '#'; end++)
        ;
    *end = 0;
    for (bang = p; *bang && *bang != '!'; bang++)
        ;
    if (*bang != '!' || bang - p >= 28)
        return;
    *bang = 0;
    lstrcpynA(dll, p, sizeof(dll));
    lstrcatA(dll, ".dll");
    for (i = 0; i < *ndll; i++) {
        if (lstrcmpiA(dlls[i], dll) == 0) {
            h = mods[i];
            break;
        }
    }
    if (i == *ndll && *ndll < MAXDLL) {
        h = LoadLibraryA(dll);
        lstrcpynA(dlls[*ndll], dll, 32);
        mods[*ndll] = h;
        (*ndll)++;
    }
    put(p);
    put("!");
    put(bang + 1);
    if (h == NULL)
        put(" NODLL\r\n");
    else if (bang[1] == '#')
        put(" ORDINAL-NOT-CHECKED\r\n");
    else if (GetProcAddress(h, bang + 1) != NULL)
        put(" OK\r\n");
    else
        put(" MISSING\r\n");
}

/* Entry point (wlink option start=_apichk_start). */
void __cdecl apichk_start(void);

void __cdecl apichk_start(void)
{
    char dir[MAX_PATH], path[MAX_PATH];
    char dlls[MAXDLL][32];
    HMODULE mods[MAXDLL];
    static char buf[32768];
    HANDLE in;
    DWORD len = 0;
    char *line, *p;
    int ndll = 0;

    dir_of_exe(dir, sizeof(dir));
    lstrcpyA(path, dir);
    lstrcatA(path, "ALLOWED.TXT");
    in = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                     0, NULL);
    lstrcpyA(path, dir);
    lstrcatA(path, "APICHK.OUT");
    s_out = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (s_out == INVALID_HANDLE_VALUE)
        ExitProcess(2);
    if (in == INVALID_HANDLE_VALUE) {
        put("ALLOWED.TXT not found next to APICHK.EXE\r\n");
        CloseHandle(s_out);
        ExitProcess(1);
    }
    ReadFile(in, buf, sizeof(buf) - 1, &len, NULL);
    CloseHandle(in);
    buf[len] = 0;

    line = buf;
    for (p = buf; ; p++) {
        if (*p == '\n' || *p == '\r' || *p == 0) {
            char c = *p;
            *p = 0;
            check_line(line, dlls, mods, &ndll);
            if (c == 0)
                break;
            line = p + 1;
        }
    }
    CloseHandle(s_out);
    ExitProcess(0);
}

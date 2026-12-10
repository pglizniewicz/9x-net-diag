/*
 * The report as a file and on the clipboard, and the header of a run.
 * The text itself: report.c.
 */
#include "report.h"

/* Reports larger than this are not NetDiag reports (a report of a
 * Windows 98 SE VM with three protocols has about 40 KB). */
#define RP_FILE_MAX     (4UL * 1024 * 1024)

void report_stamp(Model *m)
{
    SYSTEMTIME st;
    DWORD len = sizeof(m->computer);

    GetLocalTime(&st);
    s_fmt(m->generated, sizeof(m->generated), "%04u-%02u-%02u %02u:%02u:%02u",
          st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    if (!GetComputerNameA(m->computer, &len))
        s_cpy(m->computer, "unknown", sizeof(m->computer));
    s_cpy(m->program, "NetDiag " SI_VERSION_STR, sizeof(m->program));
}

int report_load(const char *path, Model *m)
{
    HANDLE h;
    DWORD size, got = 0;
    char *buf;
    int r;

    h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return RP_NOFILE;
    size = GetFileSize(h, NULL);
    if (size == 0xFFFFFFFFUL || size > RP_FILE_MAX) {
        CloseHandle(h);
        return size == 0xFFFFFFFFUL ? RP_NOFILE : RP_NOTREPORT;
    }
    buf = (char *)mem_alloc(size + 1);
    if (buf == NULL) {
        CloseHandle(h);
        return RP_NOMEM;
    }
    if (!ReadFile(h, buf, size, &got, NULL) || got != size) {
        CloseHandle(h);
        mem_free(buf);
        return RP_NOFILE;
    }
    CloseHandle(h);
    r = report_parse(m, buf, size);
    mem_free(buf);
    return r;
}

BOOL report_save(const char *path, const TextBuf *tb)
{
    HANDLE h;
    DWORD written = 0;
    BOOL ok;

    h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return FALSE;
    ok = tb->len == 0 || WriteFile(h, tb->p, tb->len, &written, NULL);
    ok = ok && written == tb->len;
    CloseHandle(h);
    return ok;
}

BOOL report_clipboard(HWND owner, const TextBuf *tb)
{
    HGLOBAL hg;
    char *p;

    hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, tb->len + 1);
    if (hg == NULL)
        return FALSE;
    p = (char *)GlobalLock(hg);
    if (p == NULL) {
        GlobalFree(hg);
        return FALSE;
    }
    if (tb->len)
        mem_copy(p, tb->p, tb->len);
    p[tb->len] = 0;
    GlobalUnlock(hg);

    if (!OpenClipboard(owner)) {
        GlobalFree(hg);
        return FALSE;
    }
    EmptyClipboard();
    if (SetClipboardData(CF_TEXT, hg) == NULL) {
        CloseClipboard();
        /* hg is still ours when SetClipboardData fails; cppcheck's
         * windows.cfg takes it as freed in any case. */
        /* cppcheck-suppress doubleFree */
        GlobalFree(hg);
        return FALSE;
    }
    CloseClipboard();   /* the clipboard owns hg now */
    return TRUE;
}

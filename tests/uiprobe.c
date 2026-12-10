/*
 * UI probe for the Wine smoke test (not shipped).
 *
 *   uiprobe <outdir> [title]
 *
 * Waits for the NetDiag property sheet, opens each tab while the first
 * run of the checks is still going, waits for its end, writes <outdir>\uiprobe.txt with the window tree
 * (class, id, visibility, text) for every tab and captures each tab to
 * <outdir>\tab<N>.bmp. Then it opens Details of the selected check
 * (<outdir>\details.bmp) and Properties of the first adapter tree item
 * that has one (<outdir>\props.bmp), runs the checks again and closes
 * everything. Screenshots are taken with GDI inside Wine, so they do not
 * depend on the host display server.
 */
#include <windows.h>
#include <commctrl.h>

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

static BOOL CALLBACK dump_child(HWND h, LPARAM depth)
{
    char cls[64], text[256];
    RECT rc;
    GetClassNameA(h, cls, sizeof(cls));
    GetWindowTextA(h, text, sizeof(text));
    GetWindowRect(h, &rc);
    out("  %s id=%d %s %dx%d \"%s\"\r\n", cls, GetDlgCtrlID(h),
        IsWindowVisible(h) ? "visible" : "hidden",
        rc.right - rc.left, rc.bottom - rc.top, text);
    (void)depth;
    return TRUE;
}

static void pump(DWORD ms)
{
    DWORD end = GetTickCount() + ms;
    MSG msg;
    while (GetTickCount() < end) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        Sleep(50);
    }
}

static void capture(HWND h, const char *path)
{
    RECT rc;
    HDC wdc, mdc;
    HBITMAP bmp;
    BITMAPINFOHEADER bih;
    BITMAPFILEHEADER bfh;
    DWORD size, n;
    BYTE *bits;
    HANDLE f;
    int w, hh;

    SetForegroundWindow(h);
    RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW | RDW_ALLCHILDREN);
    pump(300);
    GetWindowRect(h, &rc);
    w = rc.right - rc.left;
    hh = rc.bottom - rc.top;
    wdc = GetWindowDC(h);
    mdc = CreateCompatibleDC(wdc);
    bmp = CreateCompatibleBitmap(wdc, w, hh);
    SelectObject(mdc, bmp);
    BitBlt(mdc, 0, 0, w, hh, wdc, 0, 0, SRCCOPY);

    ZeroMemory(&bih, sizeof(bih));
    bih.biSize = sizeof(bih);
    bih.biWidth = w;
    bih.biHeight = hh;
    bih.biPlanes = 1;
    bih.biBitCount = 24;
    size = ((w * 3 + 3) & ~3) * hh;
    bits = (BYTE *)HeapAlloc(GetProcessHeap(), 0, size);
    GetDIBits(mdc, bmp, 0, hh, bits, (BITMAPINFO *)&bih, DIB_RGB_COLORS);

    ZeroMemory(&bfh, sizeof(bfh));
    bfh.bfType = 0x4D42;
    bfh.bfOffBits = sizeof(bfh) + sizeof(bih);
    bfh.bfSize = bfh.bfOffBits + size;
    f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        WriteFile(f, &bfh, sizeof(bfh), &n, NULL);
        WriteFile(f, &bih, sizeof(bih), &n, NULL);
        WriteFile(f, bits, size, &n, NULL);
        CloseHandle(f);
    }
    HeapFree(GetProcessHeap(), 0, bits);
    DeleteObject(bmp);
    DeleteDC(mdc);
    ReleaseDC(h, wdc);
}

static HWND find_child_class(HWND parent, const char *cls)
{
    return FindWindowExA(parent, NULL, cls, NULL);
}

#define ID_PROPERTIES   1003    /* IDC_PROPERTIES: Details, Properties */
#define ID_REFRESH      1004    /* IDC_REFRESH: Run again */
#define RUN_WAIT_MS     120000

static HWND find_tree(HWND sheet)
{
    HWND page = NULL;
    while ((page = FindWindowExA(sheet, page, NULL, NULL)) != NULL) {
        HWND tv = find_child_class(page, "SysTreeView32");
        if (tv != NULL && IsWindowVisible(page))
            return tv;
    }
    return NULL;
}

/* Waits until Run again of the Diagnosis page is enabled: the run of the
 * checks has ended. */
static int wait_run(HWND page)
{
    DWORD start = GetTickCount();
    HWND btn = GetDlgItem(page, ID_REFRESH);

    pump(300);
    while (btn != NULL && !IsWindowEnabled(btn)) {
        if (GetTickCount() - start > RUN_WAIT_MS)
            return 0;
        pump(250);
    }
    return btn != NULL;
}

/* Clicks a button that opens a second property sheet, captures it to
 * <dir>\<name>.bmp and closes it. */
static void open_sheet(HWND sheet, HWND page, const char *dir,
                       const char *name)
{
    char path[MAX_PATH], title[128];
    HWND btn = GetDlgItem(page, ID_PROPERTIES), props;
    int tries;

    if (btn == NULL || !IsWindowEnabled(btn)) {
        out("%s: button disabled\r\n", name);
        return;
    }
    PostMessageA(page, WM_COMMAND, MAKEWPARAM(ID_PROPERTIES, BN_CLICKED),
                 (LPARAM)btn);
    pump(1500);
    props = GetLastActivePopup(sheet);
    /* Under Wine the Details sheet was still hidden after 1.5 s. */
    for (tries = 0; tries < 20 && props != NULL && props != sheet
                    && !IsWindowVisible(props); tries++)
        pump(250);
    if (props == NULL || props == sheet) {
        out("%s: no sheet opened\r\n", name);
        return;
    }
    GetWindowTextA(props, title, sizeof(title));
    out("%s sheet \"%s\":\r\n", name, title);
    EnumChildWindows(props, dump_child, 0);
    wsprintfA(path, "%s\\%s.bmp", dir, name);
    capture(props, path);
    SendMessageA(props, PSM_PRESSBUTTON, PSBTN_OK, 0);
    for (tries = 0; tries < 20 && IsWindow(props); tries++) {
        PostMessageA(props, WM_NULL, 0, 0);
        pump(250);
    }
}

int WINAPI WinMain(HINSTANCE hi, HINSTANCE hp, LPSTR cmd, int show)
{
    char dir[MAX_PATH], path[MAX_PATH], title[128];
    const char *p = cmd;
    HWND sheet = NULL, tab, diag;
    int i, n, tries;

    (void)hi; (void)hp; (void)show;
    i = 0;
    while (*p == ' ') p++;
    while (*p && *p != ' ' && i < MAX_PATH - 1) dir[i++] = *p++;
    dir[i] = 0;
    while (*p == ' ') p++;
    lstrcpynA(title, *p ? p : "Network Diagnostics", sizeof(title));

    wsprintfA(path, "%s\\uiprobe.txt", dir);
    g_out = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (g_out == INVALID_HANDLE_VALUE)
        return 2;

    for (tries = 0; tries < 100 && sheet == NULL; tries++) {
        sheet = FindWindowA(NULL, title);
        if (sheet == NULL)
            Sleep(200);
    }
    if (sheet == NULL) {
        out("sheet \"%s\" not found\r\n", title);
        CloseHandle(g_out);
        return 1;
    }
    SendMessageA(sheet, PSM_SETCURSEL, 0, 0);
    diag = (HWND)SendMessageA(sheet, PSM_GETCURRENTPAGEHWND, 0, 0);
    tab = find_child_class(sheet, "SysTabControl32");
    n = tab ? (int)SendMessageA(tab, TCM_GETITEMCOUNT, 0, 0) : 0;
    /* the other pages are created while the checks still run, as when
     * a user clicks through the tabs at once */
    for (i = 1; i < n; i++) {
        SendMessageA(sheet, PSM_SETCURSEL, (WPARAM)i, 0);
        pump(100);
    }
    out("tabs visited during the run: %s\r\n",
        IsWindowEnabled(GetDlgItem(diag, ID_REFRESH)) ? "no, it had ended"
                                                      : "yes");
    SendMessageA(sheet, PSM_SETCURSEL, 0, 0);
    out("run: %s\r\n", wait_run(diag) ? "ended" : "did not end");
    out("sheet found, %d tabs, initial tab %d\r\n", n,
        tab ? (int)SendMessageA(tab, TCM_GETCURSEL, 0, 0) : -1);

    for (i = 0; i < n; i++) {
        HWND page;
        SendMessageA(sheet, PSM_SETCURSEL, (WPARAM)i, 0);
        pump(400);
        page = (HWND)SendMessageA(sheet, PSM_GETCURRENTPAGEHWND, 0, 0);
        out("tab %d (page window %s):\r\n", i, page ? "present" : "missing");
        EnumChildWindows(sheet, dump_child, 0);
        wsprintfA(path, "%s\\tab%d.bmp", dir, i);
        capture(sheet, path);
    }

    /* Details of the selected check. */
    SendMessageA(sheet, PSM_SETCURSEL, 0, 0);
    pump(300);
    open_sheet(sheet, diag, dir, "details");

    /* Properties of the first adapter tree item that has one. */
    SendMessageA(sheet, PSM_SETCURSEL, 1, 0);
    pump(300);
    {
        HWND tv = find_tree(sheet);
        HTREEITEM item;
        if (tv != NULL) {
            item = (HTREEITEM)SendMessageA(tv, TVM_GETNEXTITEM, TVGN_ROOT, 0);
            while (item != NULL) {
                HWND btn;
                SendMessageA(tv, TVM_SELECTITEM, TVGN_CARET, (LPARAM)item);
                pump(200);
                btn = GetDlgItem(GetParent(tv), ID_PROPERTIES);
                if (btn && IsWindowEnabled(btn)) {
                    open_sheet(sheet, GetParent(tv), dir, "props");
                    break;
                }
                item = (HTREEITEM)SendMessageA(tv, TVM_GETNEXTITEM, TVGN_NEXTVISIBLE, (LPARAM)item);
            }
            if (item == NULL)
                out("props: no tree item with properties\r\n");
        }
    }

    /* Run again: frees the model under all pages and builds a new one. */
    SendMessageA(sheet, PSM_SETCURSEL, 0, 0);
    pump(300);
    SendMessageA(diag, WM_COMMAND, MAKEWPARAM(ID_REFRESH, BN_CLICKED),
                 (LPARAM)GetDlgItem(diag, ID_REFRESH));
    i = wait_run(diag);
    out("refresh: sheet %s, run %s\r\n", IsWindow(sheet) ? "alive" : "gone",
        i ? "ended" : "did not end");

    SendMessageA(sheet, PSM_PRESSBUTTON, PSBTN_OK, 0);
    /* Wine's modal sheet loop notices the end only on the next message. */
    for (tries = 0; tries < 20 && IsWindow(sheet); tries++) {
        PostMessageA(sheet, WM_NULL, 0, 0);
        pump(250);
    }
    out("closed: %s\r\n", IsWindow(sheet) ? "no" : "yes");
    CloseHandle(g_out);
    return 0;
}

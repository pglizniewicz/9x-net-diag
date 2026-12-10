/*
 * UI helpers: string table access, ListView and TreeView filling.
 * Messages and image list functions used here are all present in
 * comctl32 4.00.
 */
#include "ui.h"
#include <shellapi.h>
#include "neres.h"
#include "report.h"
#include "resource.h"

#define UI_STR_POOL 6
#define UI_STR_LEN  512

const char *ui_str(UINT id)
{
    static char pool[UI_STR_POOL][UI_STR_LEN];
    static int next;
    char *s = pool[next];
    next = (next + 1) % UI_STR_POOL;
    if (LoadStringA(g_hInst, id, s, UI_STR_LEN) <= 0)
        s_fmt(s, UI_STR_LEN, "#%u", id);
    return s;
}

int ui_msgbox(HWND owner, UINT idText, const char *arg, UINT flags)
{
    char text[SI_FMT_MAX];
    char title[128];
    s_cpy(title, ui_str(IDS_APPNAME), sizeof(title));
    s_fmt(text, sizeof(text), ui_str(idText), (LPSTR)(arg ? arg : ""));
    return MessageBoxA(owner, text, title, flags);
}

void ui_set_texts(HWND dlg, const UINT *pairs, int npairs)
{
    int i;
    for (i = 0; i < npairs; i++)
        SetDlgItemTextA(dlg, (int)pairs[2 * i], ui_str(pairs[2 * i + 1]));
}

void lv_init_kv(HWND lv)
{
    LV_COLUMNA col;
    RECT rc;
    int w;

    GetClientRect(lv, &rc);
    w = rc.right - rc.left;
    mem_zero(&col, sizeof(col));
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    col.cx = w * 2 / 5;
    col.pszText = (LPSTR)ui_str(IDS_COL_ITEM);
    col.iSubItem = 0;
    SendMessageA(lv, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
    col.cx = w - w * 2 / 5;
    col.pszText = (LPSTR)ui_str(IDS_COL_VALUE);
    col.iSubItem = 1;
    SendMessageA(lv, LVM_INSERTCOLUMNA, 1, (LPARAM)&col);
}

/* Icons of the key/value lists, slot = RS_* kind of the row (model.h)
 * up to RS_FILE: the icons of the Registry Editor of Windows 95 OSR2.1
 * PL, the closed folder of a key and the value icons "ab" (string) and
 * "011" (other types), and the icon of a file of unknown type of
 * shell32.dll. Slot RS_NONE is a transparent icon, because the list view
 * draws image iImage for every row of a list with an image list (seen
 * with comctl32 4.70). A row with a file source shows the icon that
 * Explorer shows for the file (SHGetFileInfoA); lv_fill adds those after
 * the fixed slots, and the RS_FILE slot is for a file without one. */
static const int s_lv_icon_id[] = { 0, -203, -205, -206, 0 };
#define LV_ICON_FIXED   ((int)SI_COUNTOF(s_lv_icon_id))
#define LV_FILE_ICONS   32      /* icons of the files of one page */

/* File icons of one lv_fill: files with the same icon of the system image
 * list (SHFILEINFOA.iIcon) share a slot. */
typedef struct {
    HIMAGELIST  il;
    int         n;
    int         sys[LV_FILE_ICONS];
    int         slot[LV_FILE_ICONS];
    const char *lastPath;       /* rows of one file follow each other */
    int         lastSlot;
} LvFileIcons;

/* Slot of the icon of a file. */
static int lv_file_icon(LvFileIcons *fi, const char *path)
{
    SHFILEINFOA sfi;
    int i, slot = RS_FILE;

    if (fi->lastPath != NULL && s_eqi(fi->lastPath, path))
        return fi->lastSlot;
    mem_zero(&sfi, sizeof(sfi));
    if (SHGetFileInfoA(path, 0, &sfi, sizeof(sfi), SHGFI_ICON
                       | SHGFI_SMALLICON | SHGFI_SYSICONINDEX) != 0
        && sfi.hIcon != NULL) {
        for (i = 0; i < fi->n && fi->sys[i] != sfi.iIcon; i++)
            ;
        if (i < fi->n) {
            slot = fi->slot[i];
        } else if (fi->n < LV_FILE_ICONS) {
            slot = ImageList_AddIcon(fi->il, sfi.hIcon);
            if (slot < 0) {
                slot = RS_FILE;
            } else {
                fi->sys[fi->n] = sfi.iIcon;
                fi->slot[fi->n++] = slot;
            }
        }
    }
    if (sfi.hIcon != NULL)
        DestroyIcon(sfi.hIcon);
    fi->lastPath = path;
    fi->lastSlot = slot;
    return slot;
}

void lv_fill(HWND lv, const Record *r, int page)
{
    LvFileIcons fi;
    LV_ITEMA it;
    RECT rc;
    DWORD i;
    int row = 0, idx, half, kind, n;

    SendMessageA(lv, WM_SETREDRAW, FALSE, 0);
    SendMessageA(lv, LVM_DELETEALLITEMS, 0, 0);
    /* The file icons of an earlier fill are removed. */
    mem_zero(&fi, sizeof(fi));
    fi.il = (HIMAGELIST)SendMessageA(lv, LVM_GETIMAGELIST, LVSIL_SMALL, 0);
    if (fi.il != NULL)
        for (n = ImageList_GetImageCount(fi.il); n > LV_ICON_FIXED; n--)
            ImageList_Remove(fi.il, n - 1);
    for (i = 0; r != NULL && i < rec_count(r); i++) {
        if (rec_page(r, i) != page)
            continue;
        kind = rec_srckind(r, i);
        mem_zero(&it, sizeof(it));
        it.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        it.iItem = row;
        it.iSubItem = 0;
        it.pszText = (LPSTR)rec_key(r, i);
        if (kind == RS_FILE || kind == RS_INI)
            it.iImage = fi.il != NULL ? lv_file_icon(&fi, rec_srckey(r, i))
                                      : RS_FILE;
        else
            it.iImage = kind;
        it.lParam = (LPARAM)i;
        idx = (int)SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
        if (idx < 0)
            continue;
        it.mask = LVIF_TEXT;
        it.iItem = idx;
        it.iSubItem = 1;
        it.pszText = (LPSTR)rec_val(r, i);
        SendMessageA(lv, LVM_SETITEMTEXTA, (WPARAM)idx, (LPARAM)&it);
        row++;
    }
    if (row > 0) {
        /* Size both columns to their content; long values scroll. The
         * keys get half of the list at most (registry paths such as
         * MediaResources\wave\...\SOFTWAREKEY would hide the values). */
        SendMessageA(lv, LVM_SETCOLUMNWIDTH, 0, MAKELPARAM(LVSCW_AUTOSIZE, 0));
        GetClientRect(lv, &rc);
        half = (rc.right - rc.left) / 2;
        if ((int)SendMessageA(lv, LVM_GETCOLUMNWIDTH, 0, 0) > half)
            SendMessageA(lv, LVM_SETCOLUMNWIDTH, 0, MAKELPARAM(half, 0));
        SendMessageA(lv, LVM_SETCOLUMNWIDTH, 1, MAKELPARAM(LVSCW_AUTOSIZE, 0));
    }
    SendMessageA(lv, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lv, NULL, TRUE);
}

HIMAGELIST lv_icons_create(void)
{
    BYTE andMask[16 * 16 / 8], xorMask[16 * 16 / 8];
    char win[MAX_PATH], sys[MAX_PATH], path[MAX_PATH];
    const char *dir;
    HIMAGELIST il;
    HICON icon, fallback;
    int i, ok;

    il = ImageList_Create(16, 16, ILC_COLOR8 | ILC_MASK, LV_ICON_FIXED, 8);
    if (il == NULL)
        return NULL;
    for (i = 0; i < (int)sizeof(andMask); i++)
        andMask[i] = 0xFF;
    mem_zero(xorMask, sizeof(xorMask));
    icon = CreateIcon(g_hInst, 16, 16, 1, 1, andMask, xorMask);
    ok = icon != NULL && ImageList_AddIcon(il, icon) == RS_NONE;
    if (icon != NULL)
        DestroyIcon(icon);
    /* regedit.exe is in the Windows directory, shell32.dll in the system
     * directory. A missing icon becomes the program icon, so the slot
     * numbers stay valid. */
    if (!GetWindowsDirectoryA(win, sizeof(win)))
        win[0] = 0;
    if (!GetSystemDirectoryA(sys, sizeof(sys)))
        sys[0] = 0;
    fallback = (HICON)LoadImageA(g_hInst, MAKEINTRESOURCE(IDI_APP),
                                 IMAGE_ICON, 16, 16, 0);
    for (i = RS_NONE + 1; i < LV_ICON_FIXED && ok; i++) {
        icon = NULL;
        dir = i == RS_FILE ? sys : win;
        s_fmt(path, sizeof(path), "%s\\%s", (LPSTR)dir,
              (LPSTR)(i == RS_FILE ? "shell32.dll" : "regedit.exe"));
        if (dir[0])
            ExtractIconExA(path, s_lv_icon_id[i], NULL, &icon, 1);
        ok = (icon != NULL || fallback != NULL)
             && ImageList_AddIcon(il, icon != NULL ? icon : fallback) == i;
        if (icon != NULL)
            DestroyIcon(icon);
    }
    if (fallback != NULL)
        DestroyIcon(fallback);
    if (!ok) {
        ImageList_Destroy(il);
        return NULL;
    }
    return il;
}

BOOL ui_clip_text(HWND owner, const char *text)
{
    TextBuf tb;
    BOOL ok;

    tb_init(&tb);
    tb_add(&tb, text);
    ok = report_clipboard(owner, &tb);
    tb_free(&tb);
    return ok;
}

/* Tree icons come from the files of Windows itself, so the tree looks
 * like the Network applet and Device Manager of the machine. Slot k of
 * the image list is NodeKind k; TV_ICON_OPEN follows them. A negative
 * icon number is a resource ID (ExtractIconExA convention): the Icon
 * values of the class keys Net (-5), NetTrans (-6), NetClient (-7) and
 * NetService (-8) name icons of SETUPX.DLL (Windows 98 SE registry). */
#define TV_ICON_OPEN    NK__N
#define TV_ICON_N       (NK__N + 1)

typedef struct {
    const char *file;           /* in the system directory */
    int         icon;
    const char *file2;          /* NULL = no second source */
    int         icon2;
} TvIconSrc;

static const TvIconSrc s_tv_icon_src[TV_ICON_N] = {
    { "setupx.dll",    -5 },    /* NK_ROOT: the "no adapters" item */
    { "shell32.dll",    3 },    /* NK_GROUP: closed folder */
    /* NK_ADAPTER: the mini icon of the network adapter class comes
     * first (tv_mini_icon) */
    { "setupx.dll",    -5 },
    { "setupx.dll",    -6 },    /* NK_PROTOCOL */
    { "setupx.dll",    -7 },    /* NK_CLIENT */
    { "setupx.dll",    -8 },    /* NK_SERVICE */
    { "setupx.dll",    -5 },    /* NK_CHECK (not in the tree) */
    { "shell32.dll",    4 }     /* TV_ICON_OPEN: open folder */
};

/* The adapter icon: Device Manager of Windows 95 and 98 draws a network
 * adapter with cell 15 of the class mini-icon strip, bitmap 1201 of
 * SETUPX.DLL (the class table of SETUPX.DLL: net = 15; seen in SndInfo). */
#define TV_MINI_FILE    "setupx.dll"
#define TV_MINI_BITMAP  1201
#define TV_MINI_NET     15
#define TV_MINI_MAX     65536UL /* 13168 bytes in Windows 98 SE */

static int tv_file_read(void *ctx, DWORD off, void *dst, DWORD n)
{
    HANDLE h = *(HANDLE *)ctx;
    DWORD got = 0;

    if (SetFilePointer(h, (LONG)off, NULL, FILE_BEGIN) == (DWORD)-1)
        return 0;
    return ReadFile(h, dst, n, &got, NULL) && got == n;
}

/* The 16x16 mini icon of cell 'index' of the strip, NULL when there is
 * none (no SETUPX.DLL: Windows NT). */
static HICON tv_mini_icon(const char *sys, int index)
{
    char path[MAX_PATH];
    BYTE icon[NE_MINI_ICON_SIZE];
    BYTE *dib = NULL;
    HICON hi = NULL;
    HANDLE h;
    DWORD off, len;

    if (sys[0] == 0)
        return NULL;
    s_fmt(path, sizeof(path), "%s\\%s", (LPSTR)sys, (LPSTR)TV_MINI_FILE);
    h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return NULL;
    if (ne_find(tv_file_read, &h, NE_RT_BITMAP, TV_MINI_BITMAP, &off, &len)
        && len > 0 && len <= TV_MINI_MAX
        && (dib = (BYTE *)mem_alloc(len)) != NULL
        && tv_file_read(&h, off, dib, len)
        && ne_mini_icon(dib, len, index, icon))
        /* CreateIconFromResource takes no size: on Windows 95 OSR2.1
         * its icon came out dark, with pixels missing, in the 16 x 16
         * image list; with 16 x 16 here the icon equals the cell of the
         * strip (seen in SndInfo). */
        hi = CreateIconFromResourceEx(icon, NE_MINI_ICON_SIZE, TRUE,
                                      0x00030000, 16, 16, 0);
    if (dib != NULL)
        mem_free(dib);
    CloseHandle(h);
    return hi;
}

/* The 16x16 icon of one source, NULL when there is none. */
static HICON tv_icon_load(const char *sys, const char *file, int icon)
{
    char path[MAX_PATH];
    HICON small = NULL;

    if (sys[0] == 0 || file == NULL)
        return NULL;
    s_fmt(path, sizeof(path), "%s\\%s", (LPSTR)sys, (LPSTR)file);
    ExtractIconExA(path, icon, NULL, &small, 1);
    return small;
}

HIMAGELIST tv_icons_create(void)
{
    char sys[MAX_PATH];
    HIMAGELIST il;
    HICON fallback, small;
    int i, ok = 1;

    /* An icon that is missing (no file, no such ID) is replaced by the
     * program icon, so the slot numbers stay valid. */
    fallback = (HICON)LoadImageA(g_hInst, MAKEINTRESOURCE(IDI_APP),
                                 IMAGE_ICON, 16, 16, 0);
    if (fallback == NULL)
        return NULL;
    il = ImageList_Create(16, 16, ILC_COLOR8 | ILC_MASK, TV_ICON_N, 0);
    if (il == NULL) {
        DestroyIcon(fallback);
        return NULL;
    }
    if (!GetSystemDirectoryA(sys, sizeof(sys)))
        sys[0] = 0;
    for (i = 0; i < TV_ICON_N && ok; i++) {
        small = i == NK_ADAPTER || i == NK_ROOT
                ? tv_mini_icon(sys, TV_MINI_NET) : NULL;
        if (small == NULL)
            small = tv_icon_load(sys, s_tv_icon_src[i].file,
                                 s_tv_icon_src[i].icon);
        if (small == NULL)
            small = tv_icon_load(sys, s_tv_icon_src[i].file2,
                                 s_tv_icon_src[i].icon2);
        ok = ImageList_AddIcon(il, small != NULL ? small : fallback) == i;
        if (small != NULL)
            DestroyIcon(small);
    }
    DestroyIcon(fallback);
    if (!ok) {
        ImageList_Destroy(il);
        return NULL;
    }
    return il;
}

HTREEITEM tv_add(HWND tv, HTREEITEM parent, const char *text, Node *n,
                 int ghost)
{
    TV_INSERTSTRUCTA ins;
    mem_zero(&ins, sizeof(ins));
    ins.hParent = parent;
    ins.hInsertAfter = TVI_LAST;
    ins.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_IMAGE | TVIF_SELECTEDIMAGE
                  | TVIF_STATE;
    ins.item.stateMask = TVIS_CUT;
    ins.item.state = ghost ? TVIS_CUT : 0;
    ins.item.pszText = (LPSTR)text;
    ins.item.lParam = (LPARAM)n;
    if (n == NULL)
        ins.item.iImage = NK_ROOT;
    else
        ins.item.iImage = n->kind >= 0 && n->kind < NK__N ? n->kind : NK_GROUP;
    ins.item.iSelectedImage = ins.item.iImage == NK_GROUP ? TV_ICON_OPEN
                                                          : ins.item.iImage;
    return (HTREEITEM)SendMessageA(tv, TVM_INSERTITEMA, 0, (LPARAM)&ins);
}

HIMAGELIST st_icons_create(void)
{
    HIMAGELIST il;
    HBITMAP bm;

    il = ImageList_Create(16, 16, ILC_COLOR4 | ILC_MASK, ST__N, 0);
    if (il == NULL)
        return NULL;
    bm = LoadBitmapA(g_hInst, MAKEINTRESOURCE(IDB_STATUS));
    if (bm == NULL || ImageList_AddMasked(il, bm, RGB(255, 0, 255)) != 0) {
        if (bm != NULL)
            DeleteObject(bm);
        ImageList_Destroy(il);
        return NULL;
    }
    DeleteObject(bm);
    return il;
}

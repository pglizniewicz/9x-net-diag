/*
 * Key/value property pages and the Properties sheet of a tree node.
 * One dialog template (IDD_KVPAGE) and one dialog procedure serve every
 * page; the page shows the rows of one Record that belong to one Page.
 */
#include "ui.h"
#include "ui_int.h"
#include "report.h"
#include "regnav.h"
#include "resource.h"
#include <shellapi.h>

/* Returns the record row of list item idx, or -1 when there is none. */
static int kv_row(HWND lv, int idx)
{
    LV_ITEMA it;

    if (idx < 0)
        return -1;
    mem_zero(&it, sizeof(it));
    it.mask = LVIF_PARAM;
    it.iItem = idx;
    if (!SendMessageA(lv, LVM_GETITEMA, 0, (LPARAM)&it))
        return -1;
    return (int)it.lParam;
}

/* Shows the registry source of row i in the Registry Editor. When a key
 * is missing or regedit does not start or respond, the key path goes to
 * the clipboard and a message says why; a missing value only gives a
 * message. */
static void show_in_regedit(HWND dlg, const Record *r, DWORD i)
{
    char reached[512];
    const char *key = rec_srckey(r, i);
    HCURSOR old;
    UINT id;
    int res;

    old = SetCursor(LoadCursorA(NULL, (LPCSTR)IDC_WAIT));
    res = regnav_show(key, rec_srckind(r, i) == RS_KEY ? NULL
                                                        : rec_srcname(r, i),
                      reached, sizeof(reached));
    SetCursor(old);
    switch (res) {
    case RN_OK:
        return;
    case RN_NOVALUE:
        ui_msgbox(GetParent(dlg), IDS_REGNAV_NOVALUE,
                  rec_srcname(r, i)[0] ? rec_srcname(r, i) : "(default)",
                  MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
        return;
    case RN_PARTIAL:
        id = IDS_REGNAV_PARTIAL;
        break;
    case RN_NOSTART:
        id = IDS_REGNAV_NOSTART;
        break;
    default:
        id = IDS_REGNAV_FAILED;
        break;
    }
    ui_clip_text(GetParent(dlg), key);
    ui_msgbox(GetParent(dlg), id, reached,
              MB_OK | MB_ICONEXCLAMATION | MB_SETFOREGROUND);
}

/* The Properties sheet of the file that Explorer shows (the "properties"
 * verb of the shell). */
static void show_file_props(HWND dlg, const char *path)
{
    SHELLEXECUTEINFOA sei;

    mem_zero(&sei, sizeof(sei));
    sei.cbSize = sizeof(sei);       /* 60, as in Windows 95 */
    sei.fMask = SEE_MASK_INVOKEIDLIST | SEE_MASK_FLAG_NO_UI;
    sei.hwnd = GetParent(dlg);
    sei.lpVerb = "properties";
    sei.lpFile = path;
    sei.nShow = SW_SHOW;
    if (!ShellExecuteExA(&sei))
        ui_msgbox(GetParent(dlg), IDS_FILEPROPS_FAILED, path,
                  MB_OK | MB_ICONEXCLAMATION);
}

/* Context menu of list item idx at pt (screen coordinates). A row with a
 * file source gets the file commands, any other row the registry
 * commands, which need a registry source; the Registry Editor is driven
 * on Windows 9x only (regnav.h). */
static void kv_menu(HWND dlg, const KvPage *kp, int idx, POINT pt)
{
    int row = kp->rec != NULL ? kv_row(GetDlgItem(dlg, IDC_LIST), idx) : -1;
    const char *src;
    int kind;
    HMENU m;
    UINT cmd;

    if (row < 0)
        return;
    kind = rec_srckind(kp->rec, (DWORD)row);
    src = rec_srckey(kp->rec, (DWORD)row);
    m = CreatePopupMenu();
    if (m == NULL)
        return;
    if (kind == RS_FILE || kind == RS_INI) {
        AppendMenuA(m, MF_STRING, IDM_FILEPROPS, ui_str(IDS_MENU_FILEPROPS));
        AppendMenuA(m, MF_STRING, IDM_COPYPATH, ui_str(IDS_MENU_COPYPATH));
    } else {
        AppendMenuA(m, MF_STRING | (kind != RS_NONE && g_is9x
                                    ? 0 : MF_GRAYED),
                    IDM_REGEDIT, ui_str(IDS_MENU_REGEDIT));
        AppendMenuA(m, MF_STRING | (kind != RS_NONE ? 0 : MF_GRAYED),
                    IDM_COPYKEY, ui_str(IDS_MENU_COPYKEY));
    }
    cmd = (UINT)TrackPopupMenu(m, TPM_LEFTALIGN | TPM_RIGHTBUTTON
                                  | TPM_RETURNCMD, pt.x, pt.y, 0, dlg, NULL);
    DestroyMenu(m);
    if (cmd == IDM_REGEDIT)
        show_in_regedit(dlg, kp->rec, (DWORD)row);
    else if (cmd == IDM_FILEPROPS)
        show_file_props(dlg, src);
    else if (cmd == IDM_COPYKEY || cmd == IDM_COPYPATH)
        ui_clip_text(GetParent(dlg), src);
}

/* Opens the menu of the item under the mouse pointer after a right
 * click. */
static void kv_menu_mouse(HWND dlg, const KvPage *kp)
{
    HWND lv = GetDlgItem(dlg, IDC_LIST);
    LV_HITTESTINFO ht;
    POINT pt;
    int idx;

    GetCursorPos(&pt);
    mem_zero(&ht, sizeof(ht));
    ht.pt = pt;
    MapWindowPoints(NULL, lv, &ht.pt, 1);
    idx = (int)SendMessageA(lv, LVM_HITTEST, 0, (LPARAM)&ht);
    kv_menu(dlg, kp, idx, pt);
}

/* Opens the menu of the selected item below its label after the menu
 * key (Shift+F10 where Windows sends WM_CONTEXTMENU for it). */
static void kv_menu_key(HWND dlg, const KvPage *kp)
{
    HWND lv = GetDlgItem(dlg, IDC_LIST);
    RECT rc;
    POINT pt;
    int idx;

    idx = (int)SendMessageA(lv, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
    if (idx < 0)
        return;
    rc.left = LVIR_LABEL;
    if (!SendMessageA(lv, LVM_GETITEMRECT, (WPARAM)idx, (LPARAM)&rc))
        return;
    pt.x = rc.left;
    pt.y = rc.bottom;
    MapWindowPoints(lv, NULL, &pt, 1);
    kv_menu(dlg, kp, idx, pt);
}

/* The Hint rows of a Check page in full, one paragraph each. */
static void fill_hint(HWND dlg, const KvPage *kp)
{
    HWND ed = GetDlgItem(dlg, IDC_HINT);
    TextBuf tb;
    DWORD i;

    if (ed == NULL)
        return;
    tb_init(&tb);
    for (i = 0; kp->rec != NULL && i < rec_count(kp->rec); i++) {
        if (rec_page(kp->rec, i) != kp->page
            || !s_eqi(rec_key(kp->rec, i), "Hint"))
            continue;
        if (tb.len > 0)
            tb_add(&tb, "\r\n\r\n");
        tb_add(&tb, rec_val(kp->rec, i));
    }
    SetWindowTextA(ed, tb.len > 0 ? tb.p : ui_str(IDS_NO_HINT));
    tb_free(&tb);
}

BOOL CALLBACK kv_page_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    HIMAGELIST il;
    KvPage *kp;

    switch (msg) {
    case WM_INITDIALOG:
        kp = (KvPage *)((PROPSHEETPAGEA *)lp)->lParam;
        SetWindowLongA(dlg, DWL_USER, (LONG)kp);
        kp->hwnd = dlg;
        lv_init_kv(GetDlgItem(dlg, IDC_LIST));
        il = lv_icons_create();
        if (il != NULL)
            SendMessageA(GetDlgItem(dlg, IDC_LIST), LVM_SETIMAGELIST,
                         LVSIL_SMALL, (LPARAM)il);
        lv_fill(GetDlgItem(dlg, IDC_LIST), kp->rec, kp->page);
        SetDlgItemTextA(dlg, IDC_HINTGROUP, ui_str(IDS_HINT_GROUP));
        fill_hint(dlg, kp);
        return TRUE;
    case WM_NOTIFY:
        kp = (KvPage *)GetWindowLongA(dlg, DWL_USER);
        if (kp != NULL && ((NMHDR *)lp)->idFrom == IDC_LIST
            && ((NMHDR *)lp)->code == NM_RCLICK) {
            kv_menu_mouse(dlg, kp);
            SetWindowLongA(dlg, DWL_MSGRESULT, TRUE);
            return TRUE;
        }
        break;
    case WM_CONTEXTMENU:
        /* The mouse menu comes from NM_RCLICK; lp is -1 for a menu
         * from the keyboard. */
        kp = (KvPage *)GetWindowLongA(dlg, DWL_USER);
        if (kp != NULL && (HWND)wp == GetDlgItem(dlg, IDC_LIST)
            && lp == (LPARAM)-1) {
            kv_menu_key(dlg, kp);
            return TRUE;
        }
        break;
    case WM_APP_REFILL:
        kp = (KvPage *)GetWindowLongA(dlg, DWL_USER);
        if (kp != NULL) {
            lv_fill(GetDlgItem(dlg, IDC_LIST), kp->rec, kp->page);
            fill_hint(dlg, kp);
        }
        return TRUE;
    case WM_DESTROY:
        kp = (KvPage *)GetWindowLongA(dlg, DWL_USER);
        if (kp != NULL)
            kp->hwnd = NULL;
        return FALSE;
    }
    return FALSE;
}

/* cppcheck-suppress constParameterPointer ; kv_page_proc changes *kp */
void kv_page_setup(PROPSHEETPAGEA *psp, KvPage *kp, char *title, int cap)
{
    s_cpy(title, ui_str(IDS_PAGE_BASE + kp->page), cap);
    mem_zero(psp, sizeof(*psp));
    psp->dwSize = SI_PSP_V1_SIZE;
    psp->dwFlags = PSP_USETITLE;
    psp->hInstance = g_hInst;
    psp->pszTemplate = MAKEINTRESOURCE(kp->page == PG_CHECK ? IDD_CHECKPAGE
                                                            : IDD_KVPAGE);
    psp->pszTitle = title;
    psp->pfnDlgProc = (DLGPROC)kv_page_proc;
    psp->lParam = (LPARAM)kp;
}

void ui_show_properties(HWND owner, Node *n)
{
    PROPSHEETPAGEA psp[PG__N];
    KvPage kp[PG__N];
    char titles[PG__N][64];
    char caption[256];
    PROPSHEETHEADERA psh;
    int page, np = 0;

    for (page = 0; page < PG__N; page++) {
        if (!rec_haspage(&n->rec, page))
            continue;
        mem_zero(&kp[np], sizeof(kp[np]));
        kp[np].rec = &n->rec;
        kp[np].page = page;
        kp[np].node = n;
        kv_page_setup(&psp[np], &kp[np], titles[np], sizeof(titles[np]));
        np++;
    }
    if (np == 0)
        return;
    for (page = 0; page < np; page++) {
        kp[page].sheet = kp;
        kp[page].nSheet = np;
    }

    s_fmt(caption, sizeof(caption), ui_str(IDS_PROPS_CAPTION), (LPSTR)n->name);
    mem_zero(&psh, sizeof(psh));
    psh.dwSize = SI_PSH_V1_SIZE;
    psh.dwFlags = PSH_PROPSHEETPAGE | PSH_NOAPPLYNOW | PSH_USECALLBACK;
    psh.hwndParent = owner;
    psh.hInstance = g_hInst;
    psh.pszCaption = caption;
    psh.nPages = np;
    psh.nStartPage = 0;
    psh.ppsp = psp;
    psh.pfnCallback = ui_sheet_callback;
    if (PropertySheetA(&psh) < 0)
        ui_msgbox(owner, IDS_ERR_SHEET, NULL, MB_OK | MB_ICONSTOP);
}

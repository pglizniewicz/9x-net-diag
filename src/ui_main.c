/*
 * Main window: a modal property sheet in the style of the Windows 95
 * Control Panel applets, with the pages "Diagnosis", "Adapters",
 * "Browsing", "Computers" and "System".
 *
 * The checks run in a worker thread (collect_run), because the name
 * queries, connections and the browse list can take many seconds; the
 * Diagnosis list shows each check as it ends. The other pages are filled
 * when the run has ended.
 *
 * A saved report can be shown instead (Open..., NETDIAG /open): the
 * model then comes from report_load, nothing runs, and the caption and
 * the status line name the computer and the time of the report. Run
 * again leaves the report and checks this computer.
 *
 * comctl32 4.00 notes:
 *  - PROPSHEETHEADERA/PROPSHEETPAGEA use dwSize = 40 (version 1 layout);
 *  - PSH_NOAPPLYNOW removes Apply, the sheet callback turns OK into
 *    "Close" and hides Cancel; Esc still closes the sheet.
 */
#include "ui.h"
#include <commdlg.h>
#include "ui_int.h"
#include "collect.h"
#include "report.h"
#include "station.h"
#include "settings.h"
#include "resource.h"

typedef struct {
    Model  *model;
    HWND    sheet;
    HWND    diag;
    HWND    adapters;
    HWND    computers;
    KvPage  browse;
    KvPage  system;
    HIMAGELIST treeIcons;
    HANDLE  worker;     /* NULL = no run in progress */
    int     running;
    /* per check, during a run: 0 not started, 1 running, 2 ended; the
     * node of a check belongs to the worker until 2 (collect.h) */
    int     phase[CK__N];
    int     viewing;    /* the model is a report read from a file */
    WNDPROC sheetProc;  /* of the sheet before sheet_subclass */
} UiState;

/* A question of the worker (collect.h CollectAsk): the worker waits on
 * done; the Diagnosis page sets answer and signals it. */
typedef struct {
    HANDLE done;
    int    answer;
} AskJob;

static UiState s_ui;

int CALLBACK ui_sheet_callback(HWND sheet, UINT msg, LPARAM lp)
{
    HWND ok, cancel;
    RECT rc;

    SI_UNUSED(lp);
    if (msg != PSCB_INITIALIZED)
        return 0;
    ok = GetDlgItem(sheet, IDOK);
    cancel = GetDlgItem(sheet, IDCANCEL);
    if (ok == NULL || cancel == NULL)
        return 0;
    SetWindowTextA(ok, ui_str(IDS_CLOSE));
    GetWindowRect(cancel, &rc);
    MapWindowPoints(NULL, sheet, (POINT *)&rc, 2);
    SetWindowPos(ok, NULL, rc.left, rc.top, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(cancel, SW_HIDE);
    return 0;
}

/* --- worker --- */

static void progress(void *ctx, int id, int ended)
{
    PostMessageA((HWND)ctx, WM_APP_CHECK, (WPARAM)id, (LPARAM)ended);
}

/* CollectAsk of the worker. If the sheet is closed before the question
 * is shown, the worker waits until the process ends (ui_run). */
static int ask(void *ctx, int question)
{
    AskJob job;

    job.answer = 0;
    job.done = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (job.done == NULL)
        return 0;
    if (PostMessageA((HWND)ctx, WM_APP_ASK, (WPARAM)question,
                     (LPARAM)&job))
        WaitForSingleObject(job.done, INFINITE);
    CloseHandle(job.done);
    return job.answer;
}

static BOOL CALLBACK ask_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static const UINT texts[] = {
        IDC_ASK_TEXT,   IDS_ASK_SHARES,
        IDC_ASK_ALWAYS, IDS_ASK_ALWAYS,
        IDYES,          IDS_YES,
        IDNO,           IDS_NO
    };
    int yes;

    SI_UNUSED(lp);
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowTextA(dlg, ui_str(IDS_APPNAME));
        ui_set_texts(dlg, texts, SI_COUNTOF(texts) / 2);
        SetFocus(GetDlgItem(dlg, IDNO));
        return FALSE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDYES:
        case IDNO:
            yes = LOWORD(wp) == IDYES;
            if (IsDlgButtonChecked(dlg, IDC_ASK_ALWAYS) == BST_CHECKED
                && !set_shares_put(yes))
                ui_msgbox(dlg, IDS_SET_FAILED, SET_KEY_TEXT,
                          MB_OK | MB_ICONEXCLAMATION);
            EndDialog(dlg, LOWORD(wp));
            return TRUE;
        case IDCANCEL:          /* Esc, the close box: no, not kept */
            EndDialog(dlg, IDNO);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static BOOL CALLBACK about_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static const UINT texts[] = {
        IDC_ABOUT_NAME,  IDS_APPNAME,
        IDC_ABOUT_LABEL, IDS_ABOUT_LABEL,
        IDC_ABOUT_OWLABEL, IDS_ABOUT_OWLABEL,
        IDOK,            IDS_OK
    };
    char text[64];

    SI_UNUSED(lp);
    switch (msg) {
    case WM_INITDIALOG:
        SetWindowTextA(dlg, ui_str(IDS_ABOUT_TITLE));
        ui_set_texts(dlg, texts, SI_COUNTOF(texts) / 2);
        s_fmt(text, sizeof(text), ui_str(IDS_ABOUT_VERSION),
              (LPSTR)SI_VERSION_STR);
        SetDlgItemTextA(dlg, IDC_ABOUT_VERSION, text);
        SetDlgItemTextA(dlg, IDC_ABOUT_URL, SI_URL);
        SetDlgItemTextA(dlg, IDC_ABOUT_OWURL, SI_OW_URL);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) {
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* The system menu of the sheet gets "Ask again before listing shares",
 * gray while no answer is remembered, and About. */
static LRESULT CALLBACK sheet_subclass(HWND w, UINT msg, WPARAM wp,
                                       LPARAM lp)
{
    if (msg == WM_INITMENUPOPUP && HIWORD(lp))
        EnableMenuItem((HMENU)wp, IDM_SYS_ASKSHARES, MF_BYCOMMAND
                       | (set_shares() == SET_ASK ? MF_GRAYED : MF_ENABLED));
    if (msg == WM_SYSCOMMAND && (wp & 0xFFF0) == IDM_SYS_ABOUT) {
        DialogBoxParamA(g_hInst, MAKEINTRESOURCE(IDD_ABOUT), w,
                        (DLGPROC)about_proc, 0);
        return 0;
    }
    if (msg == WM_SYSCOMMAND && (wp & 0xFFF0) == IDM_SYS_ASKSHARES) {
        if (set_shares_put(SET_ASK))
            ui_msgbox(w, IDS_ASKAGAIN_DONE, NULL,
                      MB_OK | MB_ICONINFORMATION);
        else
            ui_msgbox(w, IDS_SET_FAILED, SET_KEY_TEXT,
                      MB_OK | MB_ICONEXCLAMATION);
        return 0;
    }
    return CallWindowProcA(s_ui.sheetProc, w, msg, wp, lp);
}

static void sheet_menu(HWND sheet)
{
    HMENU m = GetSystemMenu(sheet, FALSE);

    if (m == NULL || s_ui.sheetProc != NULL)
        return;
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, IDM_SYS_ASKSHARES, ui_str(IDS_SYS_ASKSHARES));
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, IDM_SYS_ABOUT, ui_str(IDS_SYS_ABOUT));
    s_ui.sheetProc = (WNDPROC)SetWindowLongA(sheet, GWL_WNDPROC,
                                             (LONG)sheet_subclass);
}

static DWORD WINAPI worker_main(LPVOID arg)
{
    HWND diag = (HWND)arg;

    collect_run(s_ui.model, COLLECT_SHARES_UI, progress, ask, diag);
    PostMessageA(diag, WM_APP_DONE, 0, 0);
    return 0;
}

/* --- Adapters page --- */

static void tree_add_children(HWND tv, HTREEITEM parent, Node *n, int ghost)
{
    Node *c;
    int g;

    for (c = n->child; c != NULL; c = c->next) {
        g = ghost || c->absent;
        c->hItem = tv_add(tv, parent, c->name, c, g);
        tree_add_children(tv, (HTREEITEM)c->hItem, c, g);
        if (c->child != NULL)
            SendMessageA(tv, TVM_EXPAND, TVE_EXPAND, (LPARAM)c->hItem);
    }
}

static void tree_fill(HWND dlg)
{
    HWND tv = GetDlgItem(dlg, IDC_TREE);
    HTREEITEM first;

    SendMessageA(tv, WM_SETREDRAW, FALSE, 0);
    SendMessageA(tv, TVM_SELECTITEM, TVGN_CARET, 0);
    SendMessageA(tv, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
    if (s_ui.model != NULL && !s_ui.running) {
        tree_add_children(tv, TVI_ROOT, s_ui.model->root, 0);
        first = (HTREEITEM)SendMessageA(tv, TVM_GETNEXTITEM, TVGN_ROOT, 0);
        if (first == NULL)
            first = tv_add(tv, TVI_ROOT, ui_str(IDS_TREE_EMPTY), NULL, 0);
        if (first != NULL)
            SendMessageA(tv, TVM_SELECTITEM, TVGN_CARET, (LPARAM)first);
    }
    SendMessageA(tv, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(tv, NULL, TRUE);
}

static Node *tree_selected(HWND dlg)
{
    HWND tv = GetDlgItem(dlg, IDC_TREE);
    TV_ITEMA it;

    mem_zero(&it, sizeof(it));
    it.hItem = (HTREEITEM)SendMessageA(tv, TVM_GETNEXTITEM, TVGN_CARET, 0);
    if (it.hItem == NULL)
        return NULL;
    it.mask = TVIF_PARAM;
    if (!SendMessageA(tv, TVM_GETITEMA, 0, (LPARAM)&it))
        return NULL;
    return (Node *)it.lParam;
}

static void tree_buttons(HWND dlg)
{
    Node *n = tree_selected(dlg);
    EnableWindow(GetDlgItem(dlg, IDC_PROPERTIES),
                 n != NULL && rec_count(&n->rec) > 0);
}

static void tree_show_selected(HWND dlg)
{
    Node *n = tree_selected(dlg);
    if (n != NULL && rec_count(&n->rec) > 0)
        ui_show_properties(GetParent(dlg), n);
}

static BOOL CALLBACK adapters_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static const UINT texts[] = {
        IDC_LABEL,      IDS_ADAPTERS_LABEL,
        IDC_PROPERTIES, IDS_BTN_PROPERTIES
    };
    const NMHDR *nh;

    switch (msg) {
    case WM_INITDIALOG:
        s_ui.adapters = dlg;
        ui_set_texts(dlg, texts, SI_COUNTOF(texts) / 2);
        s_ui.treeIcons = tv_icons_create();
        if (s_ui.treeIcons != NULL)
            SendMessageA(GetDlgItem(dlg, IDC_TREE), TVM_SETIMAGELIST,
                         TVSIL_NORMAL, (LPARAM)s_ui.treeIcons);
        tree_fill(dlg);
        tree_buttons(dlg);
        return TRUE;
    case WM_APP_REFILL:
        tree_fill(dlg);
        tree_buttons(dlg);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_PROPERTIES) {
            tree_show_selected(dlg);
            return TRUE;
        }
        break;
    case WM_NOTIFY:
        nh = (const NMHDR *)lp;
        if (nh->idFrom == IDC_TREE) {
            if (nh->code == TVN_SELCHANGEDA) {
                tree_buttons(dlg);
                return TRUE;
            }
            if (nh->code == NM_DBLCLK) {
                tree_show_selected(dlg);
                return TRUE;
            }
        } else if (nh->code == PSN_KILLACTIVE) {
            /* Enter in the tree opens the Properties sheet, as in Device
             * Manager, instead of closing the sheet. */
            if (GetFocus() == GetDlgItem(dlg, IDC_TREE)
                && (GetKeyState(VK_RETURN) & 0x8000)) {
                Node *n = tree_selected(dlg);
                if (n != NULL && rec_count(&n->rec) > 0) {
                    tree_show_selected(dlg);
                    SetWindowLongA(dlg, DWL_MSGRESULT, TRUE);
                    return TRUE;
                }
            }
            SetWindowLongA(dlg, DWL_MSGRESULT, FALSE);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        s_ui.adapters = NULL;
        SendMessageA(GetDlgItem(dlg, IDC_TREE), TVM_SETIMAGELIST,
                     TVSIL_NORMAL, 0);
        if (s_ui.treeIcons != NULL)
            ImageList_Destroy(s_ui.treeIcons);
        s_ui.treeIcons = NULL;
        return FALSE;
    }
    return FALSE;
}

/* --- Computers page --- */

static int comp_width(HWND lv, const char *text)
{
    return (int)SendMessageA(lv, LVM_GETSTRINGWIDTHA, 0, (LPARAM)text) + 14;
}

/* Columns: Computer, one per protocol (station.h), Result. A protocol
 * column fits its title and the widest mark ("unbound", station.c). */
static void comp_columns(HWND lv)
{
    LV_COLUMNA col;
    RECT rc;
    int w, i, used, pw, x;

    GetClientRect(lv, &rc);
    w = rc.right - rc.left - GetSystemMetrics(SM_CXVSCROLL);
    pw = comp_width(lv, "unbound");
    for (i = 0; i < STATION_NCOL; i++) {
        x = comp_width(lv, g_stationCol[i]);
        if (x > pw)
            pw = x;
    }
    mem_zero(&col, sizeof(col));
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    col.cx = w * 27 / 100;
    used = col.cx;
    col.pszText = (LPSTR)ui_str(IDS_COL_COMPUTER);
    SendMessageA(lv, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
    for (i = 0; i < STATION_NCOL; i++) {
        col.cx = pw;
        used += col.cx;
        col.pszText = (LPSTR)g_stationCol[i];
        col.iSubItem = 1 + i;
        SendMessageA(lv, LVM_INSERTCOLUMNA, (WPARAM)(1 + i), (LPARAM)&col);
    }
    col.cx = w - used;
    if (col.cx < w / 4)
        col.cx = w / 4;
    col.pszText = (LPSTR)ui_str(IDS_COL_RESULT);
    col.iSubItem = 1 + STATION_NCOL;
    SendMessageA(lv, LVM_INSERTCOLUMNA, (WPARAM)(1 + STATION_NCOL),
                 (LPARAM)&col);
}

static void comp_text(HWND lv, int i, int sub, const char *text)
{
    LV_ITEMA it;

    mem_zero(&it, sizeof(it));
    it.mask = LVIF_TEXT;
    it.iSubItem = sub;
    it.pszText = (LPSTR)text;
    SendMessageA(lv, LVM_SETITEMTEXTA, (WPARAM)i, (LPARAM)&it);
}

/* c NULL: the row that tells why there are no computers. */
static void comp_item(HWND lv, int i, const Node *c, const char *name,
                      const char *result, int state, int param)
{
    LV_ITEMA it;
    const char *v;
    char word[16];
    int k, n;

    mem_zero(&it, sizeof(it));
    it.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
    it.iItem = i;
    it.pszText = (LPSTR)name;
    it.iImage = state;
    it.lParam = param;
    SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
    for (k = 0; c != NULL && k < STATION_NCOL; k++) {
        /* the word before the colon: "yes", "unbound" (station.c) */
        v = rec_find(&c->rec, PG_CHECK, g_stationKey[k]);
        if (v == NULL)
            continue;
        for (n = 0; v[n] && v[n] != ':' && n < (int)sizeof(word) - 1; n++)
            word[n] = v[n];
        word[n] = 0;
        comp_text(lv, i, 1 + k, word);
    }
    comp_text(lv, i, 1 + STATION_NCOL, result);
}

/* After a run or a report: one row per computer, or a row that tells
 * why there are none. */
static void comp_fill(HWND dlg)
{
    HWND lv = GetDlgItem(dlg, IDC_LIST);
    const Node *c;
    const char *why;
    LV_ITEMA it;
    int i = 0;

    SendMessageA(lv, LVM_DELETEALLITEMS, 0, 0);
    if (s_ui.model == NULL || s_ui.running)
        return;
    for (c = s_ui.model->stations->child; c != NULL; c = c->next, i++)
        comp_item(lv, i, c, c->name, c->result, c->state, i);
    if (i == 0) {
        why = rec_find(&s_ui.model->browse, PG_BROWSING, "Computers");
        comp_item(lv, 0, NULL, ui_str(IDS_COMPUTERS_NONE), why ? why : "",
                  ST_NOTRUN, -1);
        return;
    }
    mem_zero(&it, sizeof(it));
    it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    it.state = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageA(lv, LVM_SETITEMSTATE, 0, (LPARAM)&it);
}

static Node *comp_selected(HWND dlg)
{
    HWND lv = GetDlgItem(dlg, IDC_LIST);
    LV_ITEMA it;

    mem_zero(&it, sizeof(it));
    it.iItem = (int)SendMessageA(lv, LVM_GETNEXTITEM, (WPARAM)-1,
                                 LVNI_SELECTED);
    if (it.iItem < 0 || s_ui.model == NULL || s_ui.running)
        return NULL;
    it.mask = LVIF_PARAM;
    if (!SendMessageA(lv, LVM_GETITEMA, 0, (LPARAM)&it) || it.lParam < 0)
        return NULL;
    return model_station(s_ui.model, (int)it.lParam);
}

static void comp_buttons(HWND dlg)
{
    const Node *n = comp_selected(dlg);

    EnableWindow(GetDlgItem(dlg, IDC_PROPERTIES),
                 n != NULL && rec_count(&n->rec) > 0);
}

static int comp_details(HWND dlg)
{
    Node *n = comp_selected(dlg);

    if (n == NULL || rec_count(&n->rec) == 0)
        return 0;
    ui_show_properties(GetParent(dlg), n);
    return 1;
}

static BOOL CALLBACK comp_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static const UINT texts[] = {
        IDC_LABEL,      IDS_COMPUTERS_LABEL,
        IDC_PROPERTIES, IDS_BTN_DETAILS
    };
    const NMHDR *nh;
    HIMAGELIST il;
    HWND lv;

    switch (msg) {
    case WM_INITDIALOG:
        s_ui.computers = dlg;
        ui_set_texts(dlg, texts, SI_COUNTOF(texts) / 2);
        lv = GetDlgItem(dlg, IDC_LIST);
        comp_columns(lv);
        /* the list destroys the image list (no LVS_SHAREIMAGELISTS) */
        il = st_icons_create();
        if (il != NULL)
            SendMessageA(lv, LVM_SETIMAGELIST, LVSIL_SMALL, (LPARAM)il);
        comp_fill(dlg);
        comp_buttons(dlg);
        return TRUE;
    case WM_APP_REFILL:
        comp_fill(dlg);
        comp_buttons(dlg);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_PROPERTIES) {
            comp_details(dlg);
            return TRUE;
        }
        break;
    case WM_NOTIFY:
        nh = (const NMHDR *)lp;
        if (nh->idFrom == IDC_LIST) {
            if (nh->code == LVN_ITEMCHANGED) {
                comp_buttons(dlg);
                return TRUE;
            }
            if (nh->code == NM_DBLCLK) {
                comp_details(dlg);
                return TRUE;
            }
        } else if (nh->code == PSN_KILLACTIVE) {
            /* Enter in the list opens Details instead of closing */
            if (GetFocus() == GetDlgItem(dlg, IDC_LIST)
                && (GetKeyState(VK_RETURN) & 0x8000) && comp_details(dlg)) {
                SetWindowLongA(dlg, DWL_MSGRESULT, TRUE);
                return TRUE;
            }
            SetWindowLongA(dlg, DWL_MSGRESULT, FALSE);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        s_ui.computers = NULL;
        return FALSE;
    }
    return FALSE;
}

/* --- Diagnosis page --- */

static void list_columns(HWND lv)
{
    LV_COLUMNA col;
    RECT rc;
    int w;

    GetClientRect(lv, &rc);
    w = rc.right - rc.left;
    mem_zero(&col, sizeof(col));
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    col.cx = w * 3 / 8;
    col.pszText = (LPSTR)ui_str(IDS_COL_CHECK);
    col.iSubItem = 0;
    SendMessageA(lv, LVM_INSERTCOLUMNA, 0, (LPARAM)&col);
    col.cx = w - w * 3 / 8 - GetSystemMetrics(SM_CXVSCROLL);
    col.pszText = (LPSTR)ui_str(IDS_COL_RESULT);
    col.iSubItem = 1;
    SendMessageA(lv, LVM_INSERTCOLUMNA, 1, (LPARAM)&col);
}

/* 1 when the node of check id may be read: no run, or its check ended. */
static int check_ready(int id)
{
    return !s_ui.running || s_ui.phase[id] == 2;
}

static void list_update(HWND dlg, int id)
{
    HWND lv = GetDlgItem(dlg, IDC_CHECKS);
    const Node *c = s_ui.model->check[id];
    LV_ITEMA it;

    mem_zero(&it, sizeof(it));
    it.mask = LVIF_IMAGE;
    it.iItem = id;
    if (check_ready(id))
        it.iImage = c->state;
    else
        it.iImage = s_ui.phase[id] == 1 ? ST_RUNNING : ST_NOTRUN;
    SendMessageA(lv, LVM_SETITEMA, 0, (LPARAM)&it);
    it.mask = LVIF_TEXT;
    it.iSubItem = 1;
    if (check_ready(id))
        it.pszText = (LPSTR)c->result;
    else
        it.pszText = (LPSTR)(s_ui.phase[id] == 1 ? ui_str(IDS_CHECKING) : "");
    SendMessageA(lv, LVM_SETITEMTEXTA, (WPARAM)id, (LPARAM)&it);
}

static void list_fill(HWND dlg)
{
    HWND lv = GetDlgItem(dlg, IDC_CHECKS);
    LV_ITEMA it;
    int i;

    SendMessageA(lv, LVM_DELETEALLITEMS, 0, 0);
    for (i = 0; i < CK__N; i++) {
        mem_zero(&it, sizeof(it));
        it.mask = LVIF_TEXT | LVIF_IMAGE | LVIF_PARAM;
        it.iItem = i;
        it.pszText = s_ui.model->check[i]->name;
        it.iImage = ST_NOTRUN;
        it.lParam = i;
        SendMessageA(lv, LVM_INSERTITEMA, 0, (LPARAM)&it);
        list_update(dlg, i);
    }
}

/* Selects and focuses row i, so that Details opens it. */
static void list_select(HWND dlg, int i)
{
    HWND lv = GetDlgItem(dlg, IDC_CHECKS);
    LV_ITEMA it;

    mem_zero(&it, sizeof(it));
    it.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    it.state = LVIS_SELECTED | LVIS_FOCUSED;
    SendMessageA(lv, LVM_SETITEMSTATE, (WPARAM)i, (LPARAM)&it);
    SendMessageA(lv, LVM_ENSUREVISIBLE, (WPARAM)i, FALSE);
}

static int list_selected(HWND dlg)
{
    return (int)SendMessageA(GetDlgItem(dlg, IDC_CHECKS), LVM_GETNEXTITEM,
                             (WPARAM)-1, LVNI_SELECTED);
}

static void diag_buttons(HWND dlg)
{
    int i = list_selected(dlg);
    const Node *c = i >= 0 && i < CK__N && check_ready(i)
                    ? s_ui.model->check[i] : NULL;

    EnableWindow(GetDlgItem(dlg, IDC_PROPERTIES), c != NULL
                 && c->state >= ST_OK && rec_count(&c->rec) > 0);
    EnableWindow(GetDlgItem(dlg, IDC_REFRESH), !s_ui.running);
    EnableWindow(GetDlgItem(dlg, IDC_OPEN), !s_ui.running);
    EnableWindow(GetDlgItem(dlg, IDC_REPORT), !s_ui.running);
}

static void diag_details(HWND dlg)
{
    int i = list_selected(dlg);
    Node *c = i >= 0 && i < CK__N && check_ready(i)
              ? s_ui.model->check[i] : NULL;

    if (c != NULL && c->state >= ST_OK && rec_count(&c->rec) > 0)
        ui_show_properties(GetParent(dlg), c);
}

static void set_status(HWND dlg, const char *text)
{
    SetDlgItemTextA(dlg, IDC_STATUS, text);
}

/* Fills the other pages again from s_ui.model; with running set they
 * let go of it. */
static void pages_refill(void)
{
    s_ui.browse.rec = s_ui.running ? NULL : &s_ui.model->browse;
    s_ui.system.rec = s_ui.running ? NULL : &s_ui.model->sys;
    if (s_ui.browse.hwnd != NULL)
        SendMessageA(s_ui.browse.hwnd, WM_APP_REFILL, 0, 0);
    if (s_ui.system.hwnd != NULL)
        SendMessageA(s_ui.system.hwnd, WM_APP_REFILL, 0, 0);
    if (s_ui.adapters != NULL)
        SendMessageA(s_ui.adapters, WM_APP_REFILL, 0, 0);
    if (s_ui.computers != NULL)
        SendMessageA(s_ui.computers, WM_APP_REFILL, 0, 0);
}

/* Replaces the model; the pages let go of the old one first. */
static void model_swap(Model *m)
{
    s_ui.running = 1;
    pages_refill();
    model_free(s_ui.model);
    s_ui.model = m;
    s_ui.running = 0;
}

/* Caption of the sheet: the computer of a report, or the program. */
static void set_caption(void)
{
    char text[128];

    if (s_ui.sheet == NULL)
        return;
    if (s_ui.viewing)
        s_fmt(text, sizeof(text), ui_str(IDS_VIEW_CAPTION),
              (LPSTR)s_ui.model->computer);
    else
        s_cpy(text, ui_str(IDS_APPNAME), sizeof(text));
    SetWindowTextA(s_ui.sheet, text);
}

/* Starts a run on a new model; the pages let go of the old one first. */
static void run_start(HWND dlg)
{
    HCURSOR old;
    Model *m;
    DWORD tid;

    if (s_ui.running)
        return;
    m = collect_new();
    if (m == NULL) {
        ui_msgbox(GetParent(dlg), IDS_ERR_NOMEM, NULL, MB_OK | MB_ICONSTOP);
        return;
    }
    old = SetCursor(LoadCursorA(NULL, (LPCSTR)IDC_WAIT));
    s_ui.running = 1;
    pages_refill();
    model_free(s_ui.model);
    s_ui.model = m;
    if (s_ui.viewing) {
        s_ui.viewing = 0;
        set_caption();
    }
    mem_zero(s_ui.phase, sizeof(s_ui.phase));
    list_fill(dlg);
    diag_buttons(dlg);
    s_ui.worker = CreateThread(NULL, SI_THREAD_STACK, worker_main, dlg, 0,
                               &tid);
    if (s_ui.worker == NULL) {
        /* no thread: run here, without progress and questions */
        collect_run(m, COLLECT_SHARES_UI, NULL, NULL, NULL);
        PostMessageA(dlg, WM_APP_DONE, 0, 0);
    }
    SetCursor(old);
}

/* Shows the ended run or the report of s_ui.model on all pages. */
static void show_model(HWND dlg)
{
    char text[200];
    int i, bad = 0;

    for (i = 0; i < CK__N; i++) {
        list_update(dlg, i);
        if (s_ui.model->check[i]->state >= ST_WARN && !bad) {
            bad = 1;
            list_select(dlg, i);
        }
    }
    if (!bad)
        list_select(dlg, 0);
    if (s_ui.viewing) {
        s_fmt(text, sizeof(text), ui_str(IDS_VIEW_STATUS),
              (LPSTR)s_ui.model->computer, (LPSTR)s_ui.model->generated);
        set_status(dlg, text);
    } else {
        set_status(dlg, ui_str(bad ? IDS_DONE_PROBLEMS : IDS_DONE_OK));
    }
    set_caption();
    pages_refill();
    diag_buttons(dlg);
}

static void run_done(HWND dlg)
{
    if (s_ui.worker != NULL) {
        WaitForSingleObject(s_ui.worker, INFINITE);
        CloseHandle(s_ui.worker);
        s_ui.worker = NULL;
    }
    s_ui.running = 0;
    show_model(dlg);
}

/* Reads a report into a new model; NULL after a message. */
static Model *view_load(HWND owner, const char *path)
{
    Model *m = model_new();
    UINT id;
    int r;

    if (m == NULL) {
        ui_msgbox(owner, IDS_ERR_NOMEM, NULL, MB_OK | MB_ICONSTOP);
        return NULL;
    }
    r = report_load(path, m);
    if (r == RP_OK)
        return m;
    model_free(m);
    id = r == RP_NOTREPORT ? IDS_OPEN_NOTREPORT : r == RP_NEWER
         ? IDS_OPEN_NEWER : r == RP_NOMEM ? IDS_ERR_NOMEM : IDS_OPEN_FAILED;
    ui_msgbox(owner, id, path, MB_OK | MB_ICONEXCLAMATION);
    return NULL;
}

static void do_open(HWND dlg)
{
    OPENFILENAMEA ofn;
    char path[MAX_PATH];
    char filter[256];
    Model *m;
    int i;

    if (s_ui.running) {
        ui_msgbox(GetParent(dlg), IDS_BUSY, NULL, MB_OK | MB_ICONINFORMATION);
        return;
    }
    path[0] = 0;
    s_cpy(filter, ui_str(IDS_REPORT_FILTER), sizeof(filter));
    for (i = 0; filter[i]; i++) {
        if (filter[i] == '|')
            filter[i] = 0;
    }
    mem_zero(&ofn, sizeof(ofn));
    ofn.lStructSize = SI_OFN_400_SIZE;
    ofn.hwndOwner = GetParent(dlg);
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = path;
    ofn.nMaxFile = sizeof(path);
    ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY
              | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameA(&ofn))
        return;
    m = view_load(GetParent(dlg), path);
    if (m == NULL)
        return;
    model_swap(m);
    s_ui.viewing = 1;
    list_fill(dlg);
    show_model(dlg);
}

static void do_report(HWND dlg)
{
    OPENFILENAMEA ofn;
    char path[MAX_PATH];
    char filter[256];
    TextBuf tb;
    int i;

    if (s_ui.running) {
        ui_msgbox(GetParent(dlg), IDS_BUSY, NULL, MB_OK | MB_ICONINFORMATION);
        return;
    }
    s_cpy(path, ui_str(IDS_REPORT_DEFNAME), sizeof(path));
    s_cpy(filter, ui_str(IDS_REPORT_FILTER), sizeof(filter));
    for (i = 0; filter[i]; i++) {
        if (filter[i] == '|')
            filter[i] = 0;
    }
    mem_zero(&ofn, sizeof(ofn));
    ofn.lStructSize = SI_OFN_400_SIZE;
    ofn.hwndOwner = GetParent(dlg);
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = path;
    ofn.nMaxFile = sizeof(path);
    ofn.lpstrDefExt = "txt";
    ofn.Flags = OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY
              | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameA(&ofn))
        return;

    tb_init(&tb);
    report_build(s_ui.model, &tb);
    if (!report_save(path, &tb))
        ui_msgbox(GetParent(dlg), IDS_REPORT_FAILED, path, MB_OK | MB_ICONSTOP);
    else if (!report_clipboard(GetParent(dlg), &tb))
        ui_msgbox(GetParent(dlg), IDS_REPORT_CLIPFAIL, path,
                  MB_OK | MB_ICONEXCLAMATION);
    else
        ui_msgbox(GetParent(dlg), IDS_REPORT_SAVED, path,
                  MB_OK | MB_ICONINFORMATION);
    tb_free(&tb);
}

static BOOL CALLBACK diag_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    static const UINT texts[] = {
        IDC_PROPERTIES, IDS_BTN_DETAILS,
        IDC_REFRESH,    IDS_BTN_REFRESH,
        IDC_OPEN,       IDS_BTN_OPEN,
        IDC_REPORT,     IDS_BTN_REPORT
    };
    char text[160];
    const NMHDR *nh;
    HIMAGELIST il;
    HWND lv;

    switch (msg) {
    case WM_INITDIALOG:
        s_ui.diag = dlg;
        s_ui.sheet = GetParent(dlg);
        sheet_menu(s_ui.sheet);
        ui_set_texts(dlg, texts, SI_COUNTOF(texts) / 2);
        lv = GetDlgItem(dlg, IDC_CHECKS);
        list_columns(lv);
        /* the list destroys the image list (no LVS_SHAREIMAGELISTS) */
        il = st_icons_create();
        if (il != NULL)
            SendMessageA(lv, LVM_SETIMAGELIST, LVSIL_SMALL, (LPARAM)il);
        list_fill(dlg);
        if (s_ui.viewing)
            show_model(dlg);
        else
            run_start(dlg);
        return TRUE;
    case WM_APP_CHECK:
        if (wp >= CK__N && !lp && s_ui.model != NULL && s_ui.running
            && model_station(s_ui.model, (int)(wp - CK__N)) != NULL) {
            /* the names of the computers stay as they are (collect.h) */
            s_fmt(text, sizeof(text), ui_str(IDS_RUNNING_COMPUTER),
                  (LPSTR)model_station(s_ui.model, (int)(wp - CK__N))->name);
            set_status(dlg, text);
        } else if (wp < CK__N && s_ui.model != NULL && s_ui.running) {
            s_ui.phase[wp] = lp ? 2 : 1;
            list_update(dlg, (int)wp);
            if (!lp) {
                s_fmt(text, sizeof(text), ui_str(IDS_RUNNING),
                      (LPSTR)s_ui.model->check[wp]->name);
                set_status(dlg, text);
            }
            diag_buttons(dlg);
        }
        return TRUE;
    case WM_APP_ASK:
        /* owned by the topmost window of the sheet: a Details sheet or a
         * message box may be open, and ending the question enables its
         * owner again */
        set_status(dlg, ui_str(IDS_ASKING));
        ((AskJob *)lp)->answer = DialogBoxParamA(g_hInst,
            MAKEINTRESOURCE(IDD_ASKSHARES), GetLastActivePopup(GetParent(dlg)),
            (DLGPROC)ask_proc, 0) == IDYES;
        set_status(dlg, ui_str(IDS_CHECKING));
        SetEvent(((AskJob *)lp)->done);
        return TRUE;
    case WM_APP_DONE:
        run_done(dlg);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_PROPERTIES:
            diag_details(dlg);
            return TRUE;
        case IDC_REFRESH:
            run_start(dlg);
            return TRUE;
        case IDC_OPEN:
            do_open(dlg);
            return TRUE;
        case IDC_REPORT:
            do_report(dlg);
            return TRUE;
        }
        break;
    case WM_NOTIFY:
        nh = (const NMHDR *)lp;
        if (nh->idFrom == IDC_CHECKS) {
            if (nh->code == LVN_ITEMCHANGED) {
                diag_buttons(dlg);
                return TRUE;
            }
            if (nh->code == NM_DBLCLK) {
                diag_details(dlg);
                return TRUE;
            }
        } else if (nh->code == PSN_KILLACTIVE) {
            if (GetFocus() == GetDlgItem(dlg, IDC_CHECKS)
                && (GetKeyState(VK_RETURN) & 0x8000)
                && IsWindowEnabled(GetDlgItem(dlg, IDC_PROPERTIES))) {
                diag_details(dlg);
                SetWindowLongA(dlg, DWL_MSGRESULT, TRUE);
                return TRUE;
            }
            SetWindowLongA(dlg, DWL_MSGRESULT, FALSE);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        s_ui.diag = NULL;
        return FALSE;
    }
    return FALSE;
}

static void page(PROPSHEETPAGEA *psp, UINT tmpl, DLGPROC proc, char *title,
                 int cap, UINT titleId)
{
    s_cpy(title, ui_str(titleId), cap);
    mem_zero(psp, sizeof(*psp));
    psp->dwSize = SI_PSP_V1_SIZE;
    psp->dwFlags = PSP_USETITLE;
    psp->hInstance = g_hInst;
    psp->pszTemplate = MAKEINTRESOURCE(tmpl);
    psp->pszTitle = title;
    psp->pfnDlgProc = proc;
}

int ui_run(const char *openPath)
{
    PROPSHEETPAGEA psp[5];
    PROPSHEETHEADERA psh;
    char tDiag[64], tAdapters[64], tBrowse[64], tComp[64], tSystem[64];
    char caption[128];
    int r;

    if (openPath != NULL) {
        s_ui.model = view_load(NULL, openPath);
        if (s_ui.model == NULL)
            return 5;
        s_ui.viewing = 1;
    } else {
        s_ui.model = collect_new();
        if (s_ui.model == NULL) {
            ui_msgbox(NULL, IDS_ERR_NOMEM, NULL, MB_OK | MB_ICONSTOP);
            return 3;
        }
    }
    page(&psp[0], IDD_DIAG, (DLGPROC)diag_proc, tDiag, sizeof(tDiag),
         IDS_PAGE_DIAG);
    page(&psp[1], IDD_ADAPTERS, (DLGPROC)adapters_proc, tAdapters,
         sizeof(tAdapters), IDS_PAGE_ADAPTERS);
    s_ui.browse.page = PG_BROWSING;
    kv_page_setup(&psp[2], &s_ui.browse, tBrowse, sizeof(tBrowse));
    page(&psp[3], IDD_COMPUTERS, (DLGPROC)comp_proc, tComp, sizeof(tComp),
         IDS_PAGE_COMPUTERS);
    s_ui.system.page = PG_SYSTEM;
    kv_page_setup(&psp[4], &s_ui.system, tSystem, sizeof(tSystem));

    s_cpy(caption, ui_str(IDS_APPNAME), sizeof(caption));
    mem_zero(&psh, sizeof(psh));
    psh.dwSize = SI_PSH_V1_SIZE;
    psh.dwFlags = PSH_PROPSHEETPAGE | PSH_USEICONID | PSH_USECALLBACK
                | PSH_NOAPPLYNOW;
    psh.hwndParent = NULL;
    psh.hInstance = g_hInst;
    psh.pszIcon = MAKEINTRESOURCE(IDI_APP);
    psh.pszCaption = caption;
    psh.nPages = 5;
    psh.nStartPage = 0;
    psh.ppsp = psp;
    psh.pfnCallback = ui_sheet_callback;

    r = PropertySheetA(&psh);
    if (r < 0)
        ui_msgbox(NULL, IDS_ERR_SHEET, NULL, MB_OK | MB_ICONSTOP);
    /* A run that is still going keeps using the model; the process ends
     * with it. */
    if (!s_ui.running)
        model_free(s_ui.model);
    s_ui.model = NULL;
    return r < 0 ? 4 : 0;
}

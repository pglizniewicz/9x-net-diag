/*
 * Registry Editor navigation. See regnav.h.
 *
 * Seen with the regedit.exe of Windows 95 OSR2.1 PL (in SndInfo, where
 * this code comes from):
 * its window has the class "RegEdit_RegEdit" and a SysTreeView32 (keys)
 * and a SysListView32 (values) as direct children. The tree has one
 * root item ("Mój komputer") with the HKEY_* keys below it, and TVM_EXPAND
 * makes regedit add the subkeys of a key. The value list always starts
 * with the unnamed value ("(Domyślna)"), also when the key has none.
 *
 * TVM_GETITEMA and LVM_FINDITEMA take pointers that the controls
 * dereference in the process of regedit. On Windows 9x a view of a file
 * mapping backed by the swap file lies in the shared arena above 2 GB
 * at the same address in every process, so the structures and the text
 * buffer are stored there. On Windows NT this does not hold; the caller offers
 * the command on Windows 9x only.
 */
#include "regnav.h"
#include "strutil.h"
#include <commctrl.h>

#define RN_CLASS        "RegEdit_RegEdit"
#define RN_TEXT         260
#define RN_TIMEOUT      5000    /* ms per message to the regedit window */
#define RN_START_WAIT   5000    /* ms for the window of a new regedit */
#define RN_LIST_WAIT    3000    /* ms for regedit to fill the value list */
#define RN_STEP         100

typedef struct {
    TV_ITEMA     tvi;
    LV_ITEMA     lvi;
    LV_FINDINFOA lvf;
    char         text[RN_TEXT];
} RnShared;

typedef struct {
    HWND      tv;
    HWND      lv;
    RnShared *sh;
} Rn;

static LRESULT rn_send(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    DWORD_PTR r = 0;

    if (!SendMessageTimeoutA(h, msg, wp, lp, SMTO_ABORTIFHUNG, RN_TIMEOUT,
                             &r))
        return 0;
    return (LRESULT)r;
}

/* Returns the window of a running Registry Editor, else of one that the
 * call starts (*started = 1). */
static HWND rn_window(char *exe, int cap, int *started)
{
    char dir[MAX_PATH], cmd[MAX_PATH + 2];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    HWND w;
    int t;

    *started = 0;
    w = FindWindowA(RN_CLASS, NULL);
    if (w != NULL)
        return w;
    *started = 1;
    if (!GetWindowsDirectoryA(dir, sizeof(dir)))
        return NULL;
    s_fmt(exe, cap, "%s\\regedit.exe", (LPSTR)dir);
    s_fmt(cmd, sizeof(cmd), "\"%s\"", (LPSTR)exe);
    mem_zero(&si, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si,
                        &pi))
        return NULL;
    WaitForInputIdle(pi.hProcess, RN_START_WAIT);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    for (t = 0; t < RN_START_WAIT; t += RN_STEP) {
        w = FindWindowA(RN_CLASS, NULL);
        if (w != NULL)
            return w;
        Sleep(RN_STEP);
    }
    return NULL;
}

/* Reads the text of a tree item into sh->text; returns 0 when it cannot
 * be read. */
static int rn_item_text(const Rn *rn, HTREEITEM it)
{
    TV_ITEMA *tvi = &rn->sh->tvi;

    mem_zero(tvi, sizeof(*tvi));
    tvi->mask = TVIF_TEXT;
    tvi->hItem = it;
    tvi->pszText = rn->sh->text;
    tvi->cchTextMax = RN_TEXT;
    rn->sh->text[0] = 0;
    if (!rn_send(rn->tv, TVM_GETITEMA, 0, (LPARAM)tvi))
        return 0;
    /* A callback item may get a pointer to a buffer of regedit, which
     * this process cannot read. */
    if (tvi->pszText != rn->sh->text)
        return 0;
    rn->sh->text[RN_TEXT - 1] = 0;
    return 1;
}

/* Returns the item named 'name' among 'first' and its next siblings. */
static HTREEITEM rn_find_sibling(const Rn *rn, HTREEITEM first,
                                 const char *name)
{
    HTREEITEM it;

    for (it = first; it != NULL;
         it = (HTREEITEM)rn_send(rn->tv, TVM_GETNEXTITEM, TVGN_NEXT,
                                 (LPARAM)it)) {
        if (rn_item_text(rn, it) && s_eqi(rn->sh->text, name))
            return it;
    }
    return NULL;
}

/* Returns the child 'name' of 'parent'. Expanding the parent makes regedit add
 * its subkeys. When the child is missing, the subkeys may be from an
 * earlier expansion: the parent is collapsed with TVE_COLLAPSERESET,
 * which removes them and makes the next expansion notify regedit
 * again, and the search runs once more. */
static HTREEITEM rn_find_child(const Rn *rn, HTREEITEM parent,
                               const char *name)
{
    HTREEITEM it;
    int pass;

    for (pass = 0; pass < 2; pass++) {
        if (pass == 1)
            rn_send(rn->tv, TVM_EXPAND, TVE_COLLAPSE | TVE_COLLAPSERESET,
                    (LPARAM)parent);
        rn_send(rn->tv, TVM_EXPAND, TVE_EXPAND, (LPARAM)parent);
        it = (HTREEITEM)rn_send(rn->tv, TVM_GETNEXTITEM, TVGN_CHILD,
                                (LPARAM)parent);
        it = rn_find_sibling(rn, it, name);
        if (it != NULL)
            return it;
    }
    return NULL;
}

/* Returns the item of the deepest key of 'path' that exists in the tree,
 * NULL when not even the root key was found; *complete is 1 when every key of
 * the path was found. */
static HTREEITEM rn_find_key(const Rn *rn, const char *path,
                             char *reached, int cap, int *complete)
{
    char part[RN_TEXT];
    const char *p = path;
    HTREEITEM root, item = NULL, it;
    int n, missing = 0;

    *complete = 0;
    reached[0] = 0;
    root = (HTREEITEM)rn_send(rn->tv, TVM_GETNEXTITEM, TVGN_ROOT, 0);
    if (root == NULL)
        return NULL;
    while (*p) {
        for (n = 0; p[n] && p[n] != '\\' && n < RN_TEXT - 1; n++)
            part[n] = p[n];
        part[n] = 0;
        p += n;
        if (*p == '\\')
            p++;
        if (item == NULL) {
            /* The HKEY_* keys are below "My Computer"; a tree without
             * that item has them at the top level. */
            it = rn_find_child(rn, root, part);
            if (it == NULL)
                it = rn_find_sibling(rn, root, part);
        } else {
            it = rn_find_child(rn, item, part);
        }
        if (it == NULL) {
            missing = 1;
            break;
        }
        item = it;
        if (reached[0])
            s_cat(reached, "\\", cap);
        s_cat(reached, part, cap);
    }
    *complete = item != NULL && !missing;
    return item;
}

/* Index of value 'name' in the value list, -1 = not there. The unnamed
 * value is the first row. */
static int rn_find_value(const Rn *rn, const char *name)
{
    if (name[0] == 0)
        return (int)rn_send(rn->lv, LVM_GETITEMCOUNT, 0, 0) > 0 ? 0 : -1;
    s_cpy(rn->sh->text, name, RN_TEXT);
    mem_zero(&rn->sh->lvf, sizeof(rn->sh->lvf));
    rn->sh->lvf.flags = LVFI_STRING;
    rn->sh->lvf.psz = rn->sh->text;
    return (int)rn_send(rn->lv, LVM_FINDITEMA, (WPARAM)-1,
                        (LPARAM)&rn->sh->lvf);
}

static void rn_set_state(const Rn *rn, int idx, UINT state)
{
    LV_ITEMA *lvi = &rn->sh->lvi;

    mem_zero(lvi, sizeof(*lvi));
    lvi->stateMask = LVIS_SELECTED | LVIS_FOCUSED;
    lvi->state = state;
    rn_send(rn->lv, LVM_SETITEMSTATE, (WPARAM)idx, (LPARAM)lvi);
}

/* Selects value 'name' in the list, which regedit fills some time after
 * the key selection changed (rn_select_key). */
static int rn_select_value(const Rn *rn, const char *name)
{
    int idx = -1, t;

    for (t = 0; t <= RN_LIST_WAIT; t += RN_STEP) {
        idx = rn_find_value(rn, name);
        if (idx >= 0)
            break;
        Sleep(RN_STEP);
    }
    if (idx < 0)
        return 0;
    rn_set_state(rn, -1, 0);
    rn_set_state(rn, idx, LVIS_SELECTED | LVIS_FOCUSED);
    rn_send(rn->lv, LVM_ENSUREVISIBLE, (WPARAM)idx, FALSE);
    return 1;
}

/* Selects the key of 'item'. The Windows 95 regedit fills the value list
 * of a newly selected key later, not while it handles TVM_SELECTITEM,
 * so for a while the list shows the values of the key selected before
 * (seen in SndInfo). When a value is to be selected, the list is
 * emptied first: a value found in it afterwards is one of the new key. */
static void rn_select_key(const Rn *rn, HTREEITEM item, int value)
{
    HTREEITEM before;

    before = (HTREEITEM)rn_send(rn->tv, TVM_GETNEXTITEM, TVGN_CARET, 0);
    if (value && item != before)
        rn_send(rn->lv, LVM_DELETEALLITEMS, 0, 0);
    rn_send(rn->tv, TVM_SELECTITEM, TVGN_CARET, (LPARAM)item);
    rn_send(rn->tv, TVM_ENSUREVISIBLE, 0, (LPARAM)item);
}

/* Writes into msg why not even the root key of the path was found. */
static void rn_failure(const Rn *rn, char *msg, int cap)
{
    HTREEITEM root;

    root = (HTREEITEM)rn_send(rn->tv, TVM_GETNEXTITEM, TVGN_ROOT, 0);
    if (root == NULL)
        s_cpy(msg, "the tree has no items", cap);
    else if (!rn_item_text(rn, root))
        s_cpy(msg, "TVM_GETITEMA gives no readable text", cap);
    else
        s_fmt(msg, cap, "no root key of the path below \"%s\"",
              (LPSTR)rn->sh->text);
}

static void rn_activate(HWND w)
{
    if (IsIconic(w))
        ShowWindow(w, SW_RESTORE);
    SetForegroundWindow(w);
}

/* Tab in the tree of regedit moves the keyboard focus to the value list,
 * where the selected value is then highlighted. On activation regedit
 * gives the focus back to the pane that had it last, the tree in a
 * Registry Editor that has just started; in another one the pane is not
 * known, and Tab would move the focus from the list to the tree. Giving
 * the focus directly with SetFocus needs AttachThreadInput, and on
 * Windows 95 that left no window with the keyboard focus after the
 * threads were detached (seen in SndInfo). */
static void rn_focus_list(HWND tv)
{
    PostMessageA(tv, WM_KEYDOWN, VK_TAB, 0x000F0001L);
    PostMessageA(tv, WM_KEYUP, VK_TAB, 0xC00F0001L);
}

int regnav_show(const char *path, const char *name, char *reached, int cap)
{
    HANDLE map;
    HWND w;
    HTREEITEM item;
    Rn rn;
    int complete, started, r;

    reached[0] = 0;
    w = rn_window(reached, cap, &started);
    if (w == NULL)
        return RN_NOSTART;
    reached[0] = 0;
    rn.tv = FindWindowExA(w, NULL, "SysTreeView32", NULL);
    rn.lv = FindWindowExA(w, NULL, "SysListView32", NULL);
    if (rn.tv == NULL || rn.lv == NULL) {
        s_cpy(reached, "no SysTreeView32 or SysListView32 child window", cap);
        return RN_FAILED;
    }
    map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                             sizeof(RnShared), NULL);
    rn.sh = map != NULL ? (RnShared *)MapViewOfFile(map, FILE_MAP_WRITE, 0,
                                                    0, 0)
                        : NULL;
    if (rn.sh == NULL) {
        s_fmt(reached, cap, "no shared memory (error %lu)", GetLastError());
        if (map != NULL)
            CloseHandle(map);
        return RN_FAILED;
    }

    rn_activate(w);
    item = rn_find_key(&rn, path, reached, cap, &complete);
    if (item == NULL) {
        r = RN_FAILED;
        rn_failure(&rn, reached, cap);
    } else {
        rn_select_key(&rn, item, complete && name != NULL);
        if (!complete)
            r = RN_PARTIAL;
        else if (name == NULL)
            r = RN_OK;
        else
            r = rn_select_value(&rn, name) ? RN_OK : RN_NOVALUE;
    }
    rn_activate(w);
    if (started && r == RN_OK && name != NULL)
        rn_focus_list(rn.tv);

    UnmapViewOfFile(rn.sh);
    CloseHandle(map);
    return r;
}

/*
 * User interface: main property sheet, Properties sheet, helpers.
 * Only comctl32 4.00 features are used (Windows 95 RTM).
 */
#ifndef UI_H
#define UI_H

#include "model.h"
#include <commctrl.h>

/* ui_main.c */
/* openPath = NULL: run the checks; else show that report (exit code 5
 * when it cannot be read). */
int  ui_run(const char *openPath);

/* ui_util.c */
const char *ui_str(UINT id);    /* LoadStringA into a small rotating pool */
int  ui_msgbox(HWND owner, UINT idText, const char *arg, UINT flags);
void ui_set_texts(HWND dlg, const UINT *pairs, int npairs); /* ctrl, string */
void lv_init_kv(HWND lv);
/* Icons of the key/value lists, one per RS_* kind up to RS_FILE; NULL on
 * failure. The list destroys it (no LVS_SHAREIMAGELISTS). */
HIMAGELIST lv_icons_create(void);
/* Fills the list with the rows of one page; the lParam of a list item is
 * the row index in r. The icon of a row with a registry source is its
 * RS_* kind; a row with a file source gets the icon of the file, which
 * lv_fill adds to the image list. */
void lv_fill(HWND lv, const Record *r, int page);
BOOL ui_clip_text(HWND owner, const char *text);   /* CF_TEXT */
/* Icons of the Diagnosis list, one per CheckState; NULL on failure. */
HIMAGELIST st_icons_create(void);
/* Icons for the adapter tree, one per NodeKind; NULL on failure. The
 * caller destroys the list after detaching it from the tree. */
HIMAGELIST tv_icons_create(void);
/* The item shows the icon of n->kind (NULL n: the NK_ROOT icon); lParam
 * is n.
 * ghost = 1 draws the icon ghosted (TVIS_CUT), as Device Manager of
 * Windows 2000 draws a device that is not present. */
HTREEITEM tv_add(HWND tv, HTREEITEM parent, const char *text, Node *n,
                 int ghost);

#endif

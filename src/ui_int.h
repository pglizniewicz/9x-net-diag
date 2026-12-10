/*
 * Declarations shared between the UI modules only.
 */
#ifndef UI_INT_H
#define UI_INT_H

#include "ui.h"

/* Sent to a key/value page to reload its list after a run. */
#define WM_APP_REFILL   (WM_APP + 1)
/* Posted by the worker thread to the Diagnosis page: wp = CheckId whose
 * state changed. */
#define WM_APP_CHECK    (WM_APP + 2)
/* Posted by the worker thread when the run has ended. */
#define WM_APP_DONE     (WM_APP + 3)
/* Posted by the worker thread to the Diagnosis page: wp = question
 * (COLLECT_ASK_*), lp = the AskJob that the worker waits on. */
#define WM_APP_ASK      (WM_APP + 4)

typedef struct KvPage {
    const Record *rec;
    int           page;
    HWND          hwnd;     /* page window while it exists */
    Node         *node;     /* owner of rec on a Properties page, else NULL */
    struct KvPage *sheet;   /* all pages of the Properties sheet, else NULL */
    int           nSheet;
} KvPage;

BOOL CALLBACK kv_page_proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp);
void kv_page_setup(PROPSHEETPAGEA *psp, KvPage *kp, char *title, int cap);
void ui_show_properties(HWND owner, Node *n);
int  CALLBACK ui_sheet_callback(HWND sheet, UINT msg, LPARAM lp);

#endif

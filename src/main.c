/*
 * NetDiag entry point.
 *
 *   NETDIAG                   property sheet UI; the checks start at once
 *   NETDIAG /report <file> [/shares]
 *                             run the checks and write the report to
 *                             <file>, no UI; the shares of the computers
 *                             are listed only with /shares, which sends
 *                             the Windows user name and password (as a
 *                             response made from the password, in an old
 *                             form that can be cracked) to every computer
 *                             of the browse list; the remembered answer
 *                             of the window is not read
 *   NETDIAG /open <file>      show a saved report, no checks; also
 *   NETDIAG <file>            (a report dropped on the program)
 *   NETDIAG /open <in> /report <out>
 *                             read a report and write it again, no UI
 *
 * Exit codes: 0 success, 1 bad command line, 2 report not written,
 * 3 out of memory, 4 property sheet failed, 5 report not read.
 */
#include "netdiag.h"
#include "ui.h"
#include "collect.h"
#include "report.h"
#include "sysinfo.h"
#include "resource.h"

/* Copies the next blank-separated token of *p into tok; quotes group. */
static int next_token(const char **p, char *tok, int cap)
{
    const char *s = *p;
    int n = 0, quoted = 0;

    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == 0)
        return 0;
    while (*s && (quoted || (*s != ' ' && *s != '\t'))) {
        if (*s == '"')
            quoted = !quoted;
        else if (n < cap - 1)
            tok[n++] = *s;
        s++;
    }
    tok[n] = 0;
    *p = s;
    return 1;
}

static int is_opt(const char *tok, const char *name)
{
    return (tok[0] == '/' || tok[0] == '-') && s_eqi(tok + 1, name);
}

static int run_report(const char *path, const char *openPath, int shares)
{
    TextBuf tb;
    Model *m;
    BOOL ok;
    int r;

    m = collect_new();
    if (m == NULL)
        return 3;
    if (openPath[0]) {
        r = report_load(openPath, m);
        if (r != RP_OK) {
            model_free(m);
            return r == RP_NOMEM ? 3 : 5;
        }
    } else {
        collect_run(m, shares ? COLLECT_SHARES_YES : COLLECT_SHARES_NO, NULL,
                    NULL, NULL);
    }
    tb_init(&tb);
    report_build(m, &tb);
    ok = report_save(path, &tb);
    tb_free(&tb);
    model_free(m);
    return ok ? 0 : 2;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmdLine, int show)
{
    char tok[MAX_PATH];
    char reportPath[MAX_PATH];
    char openPath[MAX_PATH];
    const char *p = cmdLine;
    BOOL report = FALSE, usage = FALSE, bad = FALSE, shares = FALSE;

    SI_UNUSED(hPrev);
    SI_UNUSED(show);
    g_hInst = hInst;
    sysinfo_init();

    reportPath[0] = 0;
    openPath[0] = 0;
    while (next_token(&p, tok, sizeof(tok))) {
        if (is_opt(tok, "report")) {
            report = TRUE;
            if (!next_token(&p, reportPath, sizeof(reportPath)))
                bad = TRUE;
        } else if (is_opt(tok, "shares")) {
            shares = TRUE;
        } else if (is_opt(tok, "open")) {
            if (openPath[0] || !next_token(&p, openPath, sizeof(openPath)))
                bad = TRUE;
        } else if (is_opt(tok, "?") || is_opt(tok, "help")) {
            usage = TRUE;
        } else if (tok[0] != '/' && tok[0] != '-' && tok[0] && !openPath[0]) {
            s_cpy(openPath, tok, sizeof(openPath));
        } else {
            bad = TRUE;
        }
    }
    /* /shares belongs to a run of /report only */
    if (shares && (!report || openPath[0]))
        bad = TRUE;
    if (usage || bad) {
        ui_msgbox(NULL, IDS_USAGE, NULL,
                  MB_OK | (usage ? MB_ICONINFORMATION : MB_ICONEXCLAMATION));
        return usage ? 0 : 1;
    }
    if (report)
        return run_report(reportPath, openPath, shares);

    InitCommonControls();
    return ui_run(openPath[0] ? openPath : NULL);
}

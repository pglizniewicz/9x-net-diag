/*
 * Text report: rendering of the Model and reading it back (report.c);
 * file, clipboard and the header of a run (repfile.c).
 */
#ifndef REPORT_H
#define REPORT_H

#include "model.h"

/* Results of report_parse and report_load. */
#define RP_OK           0
#define RP_NOTREPORT    1       /* no "NetDiag report N" first line */
#define RP_NEWER        2       /* a format newer than this program */
#define RP_NOMEM        3
#define RP_NOFILE       4       /* the file could not be read */

void report_build(const Model *m, TextBuf *tb);
/* Fills the model that model_new gave with the report in text (len
 * bytes, any line ends) and sets m->loaded. On an error the model may
 * hold part of the report. */
int  report_parse(Model *m, const char *text, DWORD len);

/* Sets the header of m: the time now, the computer name, the program. */
void report_stamp(Model *m);
int  report_load(const char *path, Model *m);
BOOL report_save(const char *path, const TextBuf *tb);
BOOL report_clipboard(HWND owner, const TextBuf *tb);

#endif

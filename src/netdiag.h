/*
 * NetDiag - network diagnostics for Windows 9x.
 * Common declarations shared by all modules.
 */
#ifndef NETDIAG_H
#define NETDIAG_H

#include <windows.h>

#define SI_VERSION_STR  "26.1"
#define SI_REPORT_FMT   "2"
/* Source code and releases; shown in About. */
#define SI_URL          "https://github.com/pglizniewicz/9x-net-diag"

/* Stack of the worker thread and of the WNetOpenEnum thread; without a
 * size they get the 64 KB of the EXE header (Makefile, option stack). */
#define SI_THREAD_STACK (256UL * 1024)

#define SI_UNUSED(x)    (void)(x)
#define SI_COUNTOF(a)   (sizeof(a) / sizeof((a)[0]))

/* Win95-era structure sizes. comctl32 4.00 and the Win95 common dialogs
 * reject the larger sizes that newer headers report through sizeof(). */
#define SI_PSH_V1_SIZE      40  /* PROPSHEETHEADERA up to pfnCallback */
#define SI_PSP_V1_SIZE      40  /* PROPSHEETPAGEA up to pcRefParent */
#define SI_OFN_400_SIZE     76  /* OPENFILENAMEA up to lpTemplateName */
#define SI_OSVI_SIZE        148 /* OSVERSIONINFOA */

extern HINSTANCE g_hInst;
extern DWORD     g_platform;    /* VER_PLATFORM_WIN32_* from GetVersionExA */
extern BOOL      g_is9x;        /* TRUE on Windows 95/98/ME */

#endif

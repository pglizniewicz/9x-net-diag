/*
 * System information: Windows version, versions of the files of the
 * network stack, the process list.
 */
#ifndef SYSINFO_H
#define SYSINFO_H

#include "model.h"

void sysinfo_init(void);            /* sets g_platform and g_is9x */
void sysinfo_collect(Record *sys);  /* page PG_SYSTEM */

/* File version from VS_FIXEDFILEINFO in the DirectX style 4.05.00.0155;
 * FALSE when the file has no version resource. */
BOOL sysinfo_file_version(const char *path, char *dst, int cap);

/* The same version as the two DWORDs of VS_FIXEDFILEINFO
 * (dwFileVersionMS, dwFileVersionLS). */
BOOL sysinfo_file_version_num(const char *path, DWORD *ms, DWORD *ls);

#endif

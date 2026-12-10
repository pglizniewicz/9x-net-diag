/*
 * Minimal stand-in for <windows.h> for the host test (gcc on Linux).
 * Only what strutil.c, model.c and report.c use. DWORD is unsigned long
 * as in the Win32 headers, so that "%lu" means the same to wvsprintfA
 * and to vsnprintf.
 */
#ifndef SI_HOST_WINDOWS_H
#define SI_HOST_WINDOWS_H

#include <stddef.h>
#include <stdarg.h>

typedef unsigned long  DWORD;
typedef unsigned short WORD;
typedef unsigned char  BYTE;
typedef int            BOOL;
typedef unsigned int   UINT;
typedef long           LONG;
typedef void          *HANDLE;
typedef void          *HINSTANCE;
typedef void          *HWND;
typedef char          *LPSTR;
typedef const char    *LPCSTR;

typedef struct {
    DWORD Data1;
    WORD  Data2;
    WORD  Data3;
    BYTE  Data4[8];
} GUID;

#define TRUE    1
#define FALSE   0
#define MAX_PATH 260
#define HEAP_ZERO_MEMORY 0x00000008

HANDLE GetProcessHeap(void);
void  *HeapAlloc(HANDLE heap, DWORD flags, size_t n);
void  *HeapReAlloc(HANDLE heap, DWORD flags, void *p, size_t n);
BOOL   HeapFree(HANDLE heap, DWORD flags, void *p);
int    wvsprintfA(LPSTR dst, LPCSTR fmt, va_list ap);
LPSTR  lstrcpynA(LPSTR dst, LPCSTR src, int cap);
int    lstrlenA(LPCSTR s);

#endif

/*
 * The Win32 functions of tests/host/windows.h on the C library.
 * HeapReAlloc with HEAP_ZERO_MEMORY zero-fills the new tail, so every
 * block carries its size in front of it. vsnprintf is C99; the rest of
 * the host build is C89.
 */
#define _ISOC99_SOURCE
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HDR sizeof(size_t)

HANDLE GetProcessHeap(void)
{
    /* cppcheck-suppress intToPointerCast ; never dereferenced */
    return (HANDLE)1;
}

void *HeapAlloc(HANDLE heap, DWORD flags, size_t n)
{
    char *b = (char *)calloc(1, n + HDR);
    (void)heap;
    (void)flags;
    if (b == NULL)
        return NULL;
    memcpy(b, &n, HDR);
    return b + HDR;
}

void *HeapReAlloc(HANDLE heap, DWORD flags, void *p, size_t n)
{
    char *b = (char *)p - HDR;
    char *nb;
    size_t old;
    (void)heap;
    (void)flags;
    memcpy(&old, b, HDR);
    nb = (char *)realloc(b, n + HDR);
    if (nb == NULL)
        return NULL;    /* p stays valid, as with HeapReAlloc */
    b = nb;
    if (n > old)
        memset(b + HDR + old, 0, n - old);
    memcpy(b, &n, HDR);
    return b + HDR;
}

BOOL HeapFree(HANDLE heap, DWORD flags, void *p)
{
    (void)heap;
    (void)flags;
    free((char *)p - HDR);
    return TRUE;
}

/* wvsprintfA writes at most 1024 characters plus the terminator. */
int wvsprintfA(LPSTR dst, LPCSTR fmt, va_list ap)
{
    int n = vsnprintf(dst, 1025, fmt, ap);
    return n > 1024 ? 1024 : n;
}

LPSTR lstrcpynA(LPSTR dst, LPCSTR src, int cap)
{
    int i;
    for (i = 0; i < cap - 1 && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
    return dst;
}

int lstrlenA(LPCSTR s)
{
    return (int)strlen(s);
}

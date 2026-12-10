/*
 * Memory, string and formatting helpers built only on kernel32/user32.
 * The application code does not call the C runtime (no printf, malloc,
 * memcpy), so the import list stays small and the code also builds with
 * a CRT-free toolchain.
 */
#ifndef STRUTIL_H
#define STRUTIL_H

#include <stdarg.h>
#include "netdiag.h"

/* wvsprintfA writes at most 1024 characters plus the terminator. */
#define SI_FMT_MAX  1025

void  mem_free(void *p);

/* gcc 11 and later (make analyze): the attributes tell -fanalyzer which
 * function frees the blocks, so it reports leaks, double frees and uses
 * after free. mem_realloc is not named as a deallocator: the attribute
 * would mean that it always frees its argument, and it keeps the block
 * when it returns NULL. The names with underscores pass
 * tools/check_source.py, which rejects "malloc(". */
#if defined(__GNUC__) && __GNUC__ >= 11
#define SI_ALLOC(size)  __attribute__((__malloc__, __malloc__(mem_free, 1), \
                                       __alloc_size__(size)))
#else
#define SI_ALLOC(size)
#endif

void *mem_alloc(DWORD n) SI_ALLOC(1);           /* zero-filled, NULL on failure */
void *mem_realloc(void *p, DWORD n) SI_ALLOC(2); /* new tail zero-filled */
void  mem_zero(void *p, DWORD n);
void  mem_copy(void *dst, const void *src, DWORD n);
int   mem_equal(const void *a, const void *b, DWORD n);

int   s_len(const char *s);
void  s_cpy(char *dst, const char *src, int cap);
void  s_cat(char *dst, const char *src, int cap);
int   s_eqi(const char *a, const char *b);      /* case-insensitive equality */
int   s_starti(const char *s, const char *prefix);
const char *s_findi(const char *hay, const char *needle);
void  s_fmt(char *dst, int cap, const char *fmt, ...);
void  s_vfmt(char *dst, int cap, const char *fmt, va_list ap);
void  s_trim(char *s);                          /* trailing blanks */
/* Item i (from 0) of the comma-separated list in s, without the blanks
 * around it; returns 0 when the list has fewer items. */
int   s_item(char *dst, int cap, const char *s, int i);

/* Flag and enum decoding tables end with an entry whose name is NULL. */
typedef struct {
    DWORD       value;
    const char *name;
} FlagName;

/* "0x0000003C (VOLUME|LRVOLUME|0x00000030)": unknown bits shown in hex. */
void  s_flags(char *dst, int cap, DWORD v, const FlagName *tbl);
/* Exact value lookup; returns NULL when the value is not in the table. */
const char *s_enum(DWORD v, const FlagName *tbl);
/* "0x00000004 (STEREO)" or "0x00000099 (unknown)". */
void  s_enumhex(char *dst, int cap, DWORD v, const FlagName *tbl);
void  s_guid(char *dst, int cap, const GUID *g);
/* "0A 1B 2C"; bytes that do not fit become "..." ("0A 1B..."). */
void  s_hexbytes(char *dst, int cap, const BYTE *p, DWORD n);

/* Growable text buffer for the report. */
typedef struct {
    char  *p;
    DWORD  len;
    DWORD  cap;
} TextBuf;

void  tb_init(TextBuf *tb);
void  tb_free(TextBuf *tb);
void  tb_add(TextBuf *tb, const char *s);
void  tb_addf(TextBuf *tb, const char *fmt, ...);
void  tb_line(TextBuf *tb, const char *s);      /* s + CRLF */

#endif

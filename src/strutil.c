/*
 * Memory, string and formatting helpers. See strutil.h.
 */
#include "strutil.h"

void *mem_alloc(DWORD n)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1);
}

/* cppcheck-suppress constParameterPointer ; HeapReAlloc frees p */
void *mem_realloc(void *p, DWORD n)
{
    if (p == NULL)
        return mem_alloc(n);
    return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, n ? n : 1);
}

/* cppcheck-suppress constParameterPointer ; HeapFree frees p */
void mem_free(void *p)
{
    if (p != NULL)
        HeapFree(GetProcessHeap(), 0, p);
}

void mem_zero(void *p, DWORD n)
{
    BYTE *b = (BYTE *)p;
    while (n--)
        *b++ = 0;
}

void mem_copy(void *dst, const void *src, DWORD n)
{
    BYTE *d = (BYTE *)dst;
    const BYTE *s = (const BYTE *)src;
    while (n--)
        *d++ = *s++;
}

int mem_equal(const void *a, const void *b, DWORD n)
{
    const BYTE *x = (const BYTE *)a;
    const BYTE *y = (const BYTE *)b;
    while (n--) {
        if (*x++ != *y++)
            return 0;
    }
    return 1;
}

int s_len(const char *s)
{
    return s ? lstrlenA(s) : 0;
}

void s_cpy(char *dst, const char *src, int cap)
{
    if (cap <= 0)
        return;
    lstrcpynA(dst, src ? src : "", cap);
}

void s_cat(char *dst, const char *src, int cap)
{
    int n = lstrlenA(dst);
    if (n < cap - 1)
        lstrcpynA(dst + n, src ? src : "", cap - n);
}

static char lower_ascii(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

int s_eqi(const char *a, const char *b)
{
    if (a == NULL || b == NULL)
        return a == b;
    while (*a && lower_ascii(*a) == lower_ascii(*b)) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

int s_starti(const char *s, const char *prefix)
{
    if (s == NULL || prefix == NULL)
        return 0;
    while (*prefix) {
        if (lower_ascii(*s) != lower_ascii(*prefix))
            return 0;
        s++;
        prefix++;
    }
    return 1;
}

const char *s_findi(const char *hay, const char *needle)
{
    if (hay == NULL || needle == NULL)
        return NULL;
    if (*needle == 0)
        return hay;
    for (; *hay; hay++) {
        if (s_starti(hay, needle))
            return hay;
    }
    return NULL;
}

void s_vfmt(char *dst, int cap, const char *fmt, va_list ap)
{
    char tmp[SI_FMT_MAX];
    if (cap <= 0)
        return;
    wvsprintfA(tmp, fmt, ap);
    lstrcpynA(dst, tmp, cap);
}

void s_fmt(char *dst, int cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    s_vfmt(dst, cap, fmt, ap);
    va_end(ap);
}

void s_trim(char *s)
{
    int n = s_len(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'
                     || s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = 0;
}

int s_item(char *dst, int cap, const char *s, int i)
{
    int n = 0;

    for (; i > 0 && *s; s++) {
        if (*s == ',')
            i--;
    }
    if (i > 0)
        return 0;
    while (*s == ' ')
        s++;
    while (*s && *s != ',' && n < cap - 1)
        dst[n++] = *s++;
    dst[n] = 0;
    s_trim(dst);
    return 1;
}

void s_flags(char *dst, int cap, DWORD v, const FlagName *tbl)
{
    char tmp[16];
    DWORD known = 0;
    int first = 1;

    s_fmt(dst, cap, "0x%08lX", v);
    if (tbl == NULL)
        return;
    s_cat(dst, " (", cap);
    for (; tbl->name != NULL; tbl++) {
        if (tbl->value != 0 && (v & tbl->value) == tbl->value) {
            if (!first)
                s_cat(dst, "|", cap);
            s_cat(dst, tbl->name, cap);
            known |= tbl->value;
            first = 0;
        }
    }
    if (v & ~known) {
        if (!first)
            s_cat(dst, "|", cap);
        s_fmt(tmp, sizeof(tmp), "0x%08lX", v & ~known);
        s_cat(dst, tmp, cap);
        first = 0;
    }
    if (first)
        s_cat(dst, "none", cap);
    s_cat(dst, ")", cap);
}

const char *s_enum(DWORD v, const FlagName *tbl)
{
    if (tbl == NULL)
        return NULL;
    for (; tbl->name != NULL; tbl++) {
        if (tbl->value == v)
            return tbl->name;
    }
    return NULL;
}

void s_enumhex(char *dst, int cap, DWORD v, const FlagName *tbl)
{
    const char *name = s_enum(v, tbl);
    s_fmt(dst, cap, "0x%08lX (%s)", v, name ? name : "unknown");
}

void s_guid(char *dst, int cap, const GUID *g)
{
    s_fmt(dst, cap, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
          g->Data1, g->Data2, g->Data3,
          g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3],
          g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
}

void s_hexbytes(char *dst, int cap, const BYTE *p, DWORD n)
{
    static const char hex[] = "0123456789ABCDEF";
    int pos = 0, need;
    DWORD i;

    if (cap <= 0)
        return;
    for (i = 0; i < n; i++) {
        /* the byte, the "..." when bytes follow, and the 0 */
        need = (i > 0) + 2 + (i + 1 < n ? 3 : 0) + 1;
        if (pos + need > cap) {
            if (pos + 3 + 1 <= cap) {
                dst[pos++] = '.';
                dst[pos++] = '.';
                dst[pos++] = '.';
            }
            break;
        }
        if (i > 0)
            dst[pos++] = ' ';
        dst[pos++] = hex[p[i] >> 4];
        dst[pos++] = hex[p[i] & 15];
    }
    dst[pos] = 0;
}

void tb_init(TextBuf *tb)
{
    tb->p = NULL;
    tb->len = 0;
    tb->cap = 0;
}

void tb_free(TextBuf *tb)
{
    mem_free(tb->p);
    tb_init(tb);
}

void tb_add(TextBuf *tb, const char *s)
{
    DWORD n = (DWORD)s_len(s);
    if (tb->len + n + 1 > tb->cap) {
        DWORD cap = tb->cap ? tb->cap : 4096;
        char *p;
        while (tb->len + n + 1 > cap)
            cap *= 2;
        p = (char *)mem_realloc(tb->p, cap);
        if (p == NULL)
            return;
        tb->p = p;
        tb->cap = cap;
    }
    mem_copy(tb->p + tb->len, s, n);
    tb->len += n;
    tb->p[tb->len] = 0;
}

void tb_addf(TextBuf *tb, const char *fmt, ...)
{
    char tmp[SI_FMT_MAX];
    va_list ap;
    va_start(ap, fmt);
    s_vfmt(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    tb_add(tb, tmp);
}

void tb_line(TextBuf *tb, const char *s)
{
    tb_add(tb, s);
    tb_add(tb, "\r\n");
}

/*
 * Config Manager Allocation values. See cmalloc.h.
 */
#include "cmalloc.h"

#define CM_RESTYPE_MEM      1
#define CM_RESTYPE_IO       2
#define CM_RESTYPE_DMA      3
#define CM_RESTYPE_IRQ      4
#define CM_RESTYPE_IGNORED  0x8000  /* ResType_Ignored_Bit */
#define CM_IRQD_SHARE       1       /* fIRQD_Share */

#define CM_HDR      8               /* version and priority */
#define CM_DES_HDR  8               /* size and ResType */
#define CM_IO_DES   12              /* sizeof(IO_Des_s) */
#define CM_MEM_DES  16              /* sizeof(Mem_Des_s) */
#define CM_DMA_DES  4               /* sizeof(DMA_Des_s) */
#define CM_IRQ_DES  8               /* sizeof(IRQ_Des_s) */

static WORD get16(const BYTE *p)
{
    return (WORD)(p[0] | (p[1] << 8));
}

static DWORD get32(const BYTE *p)
{
    return (DWORD)p[0] | ((DWORD)p[1] << 8) | ((DWORD)p[2] << 16)
         | ((DWORD)p[3] << 24);
}

static void add_range(CmRange *r, int *n, int cap, int *more, DWORD lo,
                      DWORD hi)
{
    if (*n == cap) {
        (*more)++;
        return;
    }
    r[*n].lo = lo;
    r[*n].hi = hi;
    (*n)++;
}

int cm_decode(const BYTE *b, DWORD n, CmAlloc *a, char *why, int cap)
{
    DWORD p, size, len, type;
    const BYTE *d;
    WORD num;

    mem_zero(a, sizeof(*a));
    why[0] = 0;
    if (n < CM_HDR + 4) {
        s_fmt(why, cap, "%lu bytes", n);
        return 0;
    }
    if (get32(b) != 0x400) {
        s_fmt(why, cap, "version 0x%lX, not 0x400", get32(b));
        return 0;
    }
    for (p = CM_HDR; ; p += size) {
        if (p + 4 > n) {
            s_fmt(why, cap, "no end descriptor (%lu bytes)", n);
            return 0;
        }
        size = get32(b + p);
        if (size == 0)
            return 1;
        if (size < CM_DES_HDR || size > n - p) {
            s_fmt(why, cap, "descriptor at offset %lu has size %lu", p,
                  size);
            return 0;
        }
        type = get32(b + p + 4);
        d = b + p + CM_DES_HDR;
        len = size - CM_DES_HDR;
        if (type & CM_RESTYPE_IGNORED)
            continue;
        if (type == CM_RESTYPE_IO && len >= CM_IO_DES) {
            if (get16(d + 6) >= get16(d + 4))
                add_range(a->io, &a->nIo, CM_MAX_IO, &a->more, get16(d + 4),
                          get16(d + 6));
        } else if (type == CM_RESTYPE_MEM && len >= CM_MEM_DES) {
            if (get32(d + 8) >= get32(d + 4))
                add_range(a->mem, &a->nMem, CM_MAX_MEM, &a->more,
                          get32(d + 4), get32(d + 8));
        } else if (type == CM_RESTYPE_DMA && len >= CM_DMA_DES) {
            if (d[1] < 8)
                a->dma |= (BYTE)(1 << d[1]);
        } else if (type == CM_RESTYPE_IRQ && len >= CM_IRQ_DES) {
            num = get16(d + 2);
            if (num < 16) {
                a->irq |= (WORD)(1 << num);
                if (get16(d) & CM_IRQD_SHARE)
                    a->irqShare |= (WORD)(1 << num);
            }
        } else {
            a->other++;
        }
    }
}

int cm_has_irq(const CmAlloc *a, int irq)
{
    return irq >= 0 && irq < 16 && (a->irq & (1 << irq)) != 0;
}

int cm_has_dma(const CmAlloc *a, int ch)
{
    return ch >= 0 && ch < 8 && (a->dma & (1 << ch)) != 0;
}

int cm_has_io(const CmAlloc *a, DWORD lo, DWORD hi)
{
    int i;

    for (i = 0; i < a->nIo; i++) {
        if (a->io[i].lo <= hi && lo <= a->io[i].hi)
            return 1;
    }
    return 0;
}

static void list_add(char *dst, int cap, const char *item)
{
    if (dst[0])
        s_cat(dst, ", ", cap);
    s_cat(dst, item, cap);
}

/* Value lists of one resource type: "0220-022F, 0330-033F", "10
 * (shareable)", "1, 7", "000C8000-000CBFFF"; "" = none of that type. */
static void list_io(char *dst, int cap, const CmAlloc *a)
{
    char item[16];
    int i;

    dst[0] = 0;
    for (i = 0; i < a->nIo; i++) {
        s_fmt(item, sizeof(item), a->io[i].hi > a->io[i].lo
              ? "%04lX-%04lX" : "%04lX", a->io[i].lo, a->io[i].hi);
        list_add(dst, cap, item);
    }
}

static void list_irq(char *dst, int cap, const CmAlloc *a)
{
    char item[24];
    int i;

    dst[0] = 0;
    for (i = 0; i < 16; i++) {
        if (!cm_has_irq(a, i))
            continue;
        s_fmt(item, sizeof(item), a->irqShare & (1 << i)
              ? "%d (shareable)" : "%d", i);
        list_add(dst, cap, item);
    }
}

static void list_dma(char *dst, int cap, const CmAlloc *a)
{
    char item[8];
    int i;

    dst[0] = 0;
    for (i = 0; i < 8; i++) {
        if (!cm_has_dma(a, i))
            continue;
        s_fmt(item, sizeof(item), "%d", i);
        list_add(dst, cap, item);
    }
}

static void list_mem(char *dst, int cap, const CmAlloc *a)
{
    char item[24];
    int i;

    dst[0] = 0;
    for (i = 0; i < a->nMem; i++) {
        s_fmt(item, sizeof(item), "%08lX-%08lX", a->mem[i].lo, a->mem[i].hi);
        list_add(dst, cap, item);
    }
}

typedef void (*ListFn)(char *dst, int cap, const CmAlloc *a);

static const struct {
    const char *key;            /* row suffix */
    const char *name;           /* name in cm_text */
    ListFn      fn;
} s_types[] = {
    { "IO",  "I/O",    list_io },
    { "IRQ", "IRQ",    list_irq },
    { "DMA", "DMA",    list_dma },
    { "Mem", "memory", list_mem }
};

int cm_rows(Record *r, int page, const char *prefix, const CmAlloc *a)
{
    char key[96], val[512];
    int i, rows = 0;

    for (i = 0; i < (int)SI_COUNTOF(s_types); i++) {
        s_types[i].fn(val, sizeof(val), a);
        if (val[0] == 0)
            continue;
        s_fmt(key, sizeof(key), "%s.%s", (LPSTR)prefix,
              (LPSTR)s_types[i].key);
        rec_add(r, page, key, val);
        rows++;
    }
    if (a->more || a->other) {
        s_fmt(key, sizeof(key), "%s.Other", (LPSTR)prefix);
        rec_addf(r, page, key, "%d ranges not shown, %d descriptors of "
                 "another type", a->more, a->other);
        rows++;
    }
    if (rows == 0) {
        rec_add(r, page, prefix, "no resources");
        rows++;
    }
    return rows;
}

void cm_text(char *dst, int cap, const CmAlloc *a)
{
    char val[512];
    int i;

    dst[0] = 0;
    for (i = 0; i < (int)SI_COUNTOF(s_types); i++) {
        s_types[i].fn(val, sizeof(val), a);
        if (val[0] == 0)
            continue;
        if (dst[0])
            s_cat(dst, "; ", cap);
        s_cat(dst, s_types[i].name, cap);
        s_cat(dst, " ", cap);
        s_cat(dst, val, cap);
    }
    if (dst[0] == 0)
        s_cpy(dst, "no resources", cap);
}

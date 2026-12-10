/*
 * Resources that Config Manager gave a devnode on Windows 9x: the
 * Allocation value of HKEY_DYN_DATA\Config Manager\Enum\<devnode>, a
 * logical configuration in the layout of configmg.inc (Win95 DDK): a
 * version DWORD (0x400), a priority DWORD, then resource descriptors of
 * a size DWORD (header included), a ResType DWORD and the Mem_Des_s,
 * IO_Des_s, DMA_Des_s or IRQ_Des_s, up to a descriptor of size 0. Only
 * the *_Alloc_* fields are read; the ranges after an IO_Des_s or
 * Mem_Des_s are the requirements and do not count (seen in SndInfo,
 * where this code comes from). No Win32 call here, so that the host test can decode the values
 * of a regedit export.
 */
#ifndef CMALLOC_H
#define CMALLOC_H

#include "model.h"

#define CM_MAX_IO       16
#define CM_MAX_MEM      8

typedef struct {
    DWORD lo;
    DWORD hi;
} CmRange;

typedef struct {
    WORD    irq;                /* bit n = IRQ n */
    WORD    irqShare;           /* bit n = IRQ n with fIRQD_Share */
    BYTE    dma;                /* bit n = DMA channel n */
    int     nIo;
    CmRange io[CM_MAX_IO];
    int     nMem;
    CmRange mem[CM_MAX_MEM];
    int     more;               /* I/O or memory ranges not stored */
    int     other;              /* descriptors of another ResType */
} CmAlloc;

/* Devnode of Config Manager\Enum with its Allocation (cm_read_all in
 * registry.c). */
typedef struct {
    char    hwkey[160];         /* HardWareKey, path below HKLM\Enum */
    CmAlloc alloc;
} CmDev;

/* Decodes n bytes of an Allocation value into a. Returns 1, or 0 with
 * a reason in why when the data is not a logical configuration. */
int  cm_decode(const BYTE *b, DWORD n, CmAlloc *a, char *why, int cap);

int  cm_has_irq(const CmAlloc *a, int irq);
int  cm_has_dma(const CmAlloc *a, int ch);
int  cm_has_io(const CmAlloc *a, DWORD lo, DWORD hi);  /* any overlap */

/* Rows <prefix>.IO, <prefix>.IRQ, <prefix>.DMA, <prefix>.Mem for the
 * resource types present, or "<prefix>=no resources"; returns the
 * number of rows added. */
int  cm_rows(Record *r, int page, const char *prefix, const CmAlloc *a);

/* The same in one line: "I/O 0220-022F, 0330-033F; DMA 1, 7", or "no
 * resources". */
void cm_text(char *dst, int cap, const CmAlloc *a);

#endif

/*
 * Resources of a 16-bit Windows (NE) file, for the class mini icons of
 * SETUPX.DLL. Device Manager of Windows 95 and 98 draws the 16x16 icon of
 * a device class from bitmap 1201 of SETUPX.DLL, a strip of 16x16 cells
 * whose background colour marks the transparent pixels; the cell of a
 * class comes from a table in SETUPX.DLL (net = 15). A Win32 program
 * cannot load an NE file with LoadLibrary, so the file is read here
 * (seen in SndInfo, where this code comes from). No Win32 call: the file
 * is read through a callback, so a host test can run it under gcc.
 */
#ifndef NERES_H
#define NERES_H

#include "model.h"

/* Reads n bytes at file offset off into dst; returns 1 when all n bytes
 * were read, 0 otherwise. */
typedef int (*NeRead)(void *ctx, DWORD off, void *dst, DWORD n);

#define NE_RT_BITMAP    2

/* Finds the resource with the integer type 'type' and the integer ID
 * 'id' in the resource table of the NE file. Returns 1 and its file
 * offset and length (the length is rounded up to the alignment of the
 * table), 0 when the file is not an NE file or has no such resource. */
int ne_find(NeRead rd, void *ctx, WORD type, WORD id, DWORD *off,
            DWORD *len);

/* Size of the icon image ne_mini_icon writes: BITMAPINFOHEADER, 16
 * colours, 16x16 XOR bits with 4 bits per pixel and the AND mask. */
#define NE_MINI_ICON_SIZE   (40 + 16 * 4 + 16 * 8 + 16 * 4)

/* Builds from a strip bitmap (BITMAPINFOHEADER, colour table, bits;
 * bottom-up, 4 bits per pixel, height 16, as bitmap 1201 of SETUPX.DLL)
 * the image of cell 'index' in the format of an icon resource, which
 * CreateIconFromResource takes: the pixels of the colour of the top left
 * pixel of the strip are transparent. out must hold NE_MINI_ICON_SIZE
 * bytes. Returns 1, or 0 when the bitmap has another format or the
 * strip has no such cell. */
int ne_mini_icon(const BYTE *dib, DWORD n, int index, BYTE *out);

#endif

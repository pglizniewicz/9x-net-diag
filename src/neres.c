/*
 * NE resources and SETUPX.DLL mini icons. See neres.h.
 *
 * NE layout (Windows 3.1 SDK, "Executable-File Format"): the DOS header
 * gives the offset of the NE header at 3Ch; the NE header ("NE") gives the
 * offset of the resource table, relative to itself, at +24h. The table
 * starts with the alignment shift count (WORD), then TYPEINFO entries:
 * type ID (WORD, 8000h set = integer type; 0 = end of the table), number
 * of resources (WORD), 4 reserved bytes, and that many NAMEINFO entries of
 * 12 bytes: offset and length in alignment units (WORD each), flags,
 * resource ID (8000h set = integer ID), handle, usage.
 */
#include "neres.h"

#define NE_MAX_TYPES    64      /* TYPEINFO entries read at most */
#define NE_MINI_CELL    16

static WORD get16(const BYTE *p)
{
    return (WORD)(p[0] | (p[1] << 8));
}

static DWORD get32(const BYTE *p)
{
    return (DWORD)get16(p) | ((DWORD)get16(p + 2) << 16);
}

static void put16(BYTE *p, DWORD v)
{
    p[0] = (BYTE)v;
    p[1] = (BYTE)(v >> 8);
}

static void put32(BYTE *p, DWORD v)
{
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}

int ne_find(NeRead rd, void *ctx, WORD type, WORD id, DWORD *off,
            DWORD *len)
{
    BYTE b[12];
    DWORD ne, pos;
    WORD shift, count, i;
    int t;

    if (!rd(ctx, 0, b, 2) || b[0] != 'M' || b[1] != 'Z'
        || !rd(ctx, 0x3C, b, 4))
        return 0;
    ne = get32(b);
    if (!rd(ctx, ne, b, 2) || b[0] != 'N' || b[1] != 'E'
        || !rd(ctx, ne + 0x24, b, 2))
        return 0;
    pos = ne + get16(b);
    if (!rd(ctx, pos, b, 2))
        return 0;
    shift = get16(b);
    if (shift > 16)
        return 0;
    pos += 2;
    for (t = 0; t < NE_MAX_TYPES; t++) {
        if (!rd(ctx, pos, b, 2) || get16(b) == 0
            || !rd(ctx, pos, b, 8))
            return 0;
        count = get16(b + 2);
        pos += 8;
        if (get16(b) == (WORD)(0x8000 | type)) {
            for (i = 0; i < count; i++, pos += 12) {
                if (!rd(ctx, pos, b, 12))
                    return 0;
                if (get16(b + 6) == (WORD)(0x8000 | id)) {
                    *off = (DWORD)get16(b) << shift;
                    *len = (DWORD)get16(b + 2) << shift;
                    return 1;
                }
            }
            return 0;
        }
        pos += 12UL * count;
    }
    return 0;
}

/* Colour index of the pixel x of a row with 4 bits per pixel. */
static int pixel4(const BYTE *row, DWORD x)
{
    return (x & 1) ? row[x / 2] & 0x0F : row[x / 2] >> 4;
}

int ne_mini_icon(const BYTE *dib, DWORD n, int index, BYTE *out)
{
    DWORD hs, w, h, colors, stride, bits, x0, x, y;
    const BYTE *row;
    BYTE *xorBits, *andBits;
    int clear, black, c;

    if (n < 40)
        return 0;
    hs = get32(dib);
    w = get32(dib + 4);
    h = get32(dib + 8);
    colors = get32(dib + 32);
    if (colors == 0)
        colors = 16;
    /* 4 bits per pixel, no compression, bottom-up, height of one cell */
    if (hs < 40 || hs > n || get16(dib + 12) != 1 || get16(dib + 14) != 4
        || get32(dib + 16) != 0 || h != NE_MINI_CELL || colors > 16
        || w > 0x10000UL || index < 0)
        return 0;
    x0 = (DWORD)index * NE_MINI_CELL;
    if (x0 + NE_MINI_CELL > w)
        return 0;
    stride = (w * 4 + 31) / 32 * 4;
    bits = hs + colors * 4;
    if (bits > n || stride * h > n - bits)
        return 0;

    /* The top row of a bottom-up bitmap is the last one. */
    clear = pixel4(dib + bits + stride * (h - 1), 0);
    black = 0;
    for (c = 0; c < (int)colors; c++) {
        row = dib + hs + 4 * c;
        if (row[0] == 0 && row[1] == 0 && row[2] == 0) {
            black = c;
            break;
        }
    }

    mem_zero(out, NE_MINI_ICON_SIZE);
    put32(out, 40);
    put32(out + 4, NE_MINI_CELL);
    put32(out + 8, 2 * NE_MINI_CELL);      /* XOR and AND bitmaps */
    put16(out + 12, 1);
    put16(out + 14, 4);
    put32(out + 32, 16);
    mem_copy(out + 40, dib + hs, colors * 4);
    xorBits = out + 40 + 16 * 4;
    andBits = xorBits + NE_MINI_CELL * 8;
    /* Both images are bottom-up like the strip, so row y maps to row y. */
    for (y = 0; y < NE_MINI_CELL; y++) {
        row = dib + bits + stride * y;
        for (x = 0; x < NE_MINI_CELL; x++) {
            c = pixel4(row, x0 + x);
            if (c == clear) {
                andBits[y * 4 + x / 8] |= (BYTE)(0x80 >> (x % 8));
                c = black;
            }
            xorBits[y * 8 + x / 2] |= (BYTE)((x & 1) ? c : c << 4);
        }
    }
    return 1;
}

#!/usr/bin/env python3
"""Write the icons of NetDiag.

Usage:
    python3 -I tools/mkicon.py ico res/netdiag.ico
    python3 -I tools/mkicon.py status res/status.bmp

ico: the program icon, two computers on a cable, in 16x16 and 32x32
(the 32x32 image is the 16x16 drawing scaled by two).
status: a strip of six 16x16 cells for the Diagnosis list, in the order
of CheckState (model.h): not run, running, OK, info, warning, error.
Magenta is the transparent colour of the strip (ImageList_AddMasked).
Both use 4 bits per pixel with the standard VGA palette, which every
Windows 9x display driver supports.
"""
import struct
import sys

ICON = [
    "................",
    ".kkkkkk.........",
    ".kccccck........",
    ".kccccck........",
    ".kkkkkkk.kkkkkk.",
    "..kgggk..kccccck",
    ".kkkkkkk.kccccck",
    "....b....kkkkkkk",
    "....b.....kgggk.",
    "....b....kkkkkkk",
    "....b.......b...",
    "....bbbbbbbbb...",
    "................",
    "................",
    "................",
    "................",
]

# not run, running, OK, info, warning, error
STATUS = [
    [
        "................",
        "................",
        "................",
        "................",
        "................",
        "................",
        "................",
        ".....gg.gg.gg...",
        ".....gg.gg.gg...",
        "................",
        "................",
        "................",
        "................",
        "................",
        "................",
        "................",
    ],
    [
        "................",
        "...kkkkkkkkk....",
        "...kwwwwwwwk....",
        "....kwwwwwk.....",
        "....kwbbbwk.....",
        ".....kwbwk......",
        "......kbk.......",
        "......kwk.......",
        "......kwk.......",
        ".....kwwwk......",
        "....kwwbwwk.....",
        "....kwbbbwk.....",
        "...kwbbbbbwk....",
        "...kkkkkkkkk....",
        "................",
        "................",
    ],
    [
        "................",
        ".....GGGGGG.....",
        "...GGGGGGGGGG...",
        "..GGGGGGGGGwGG..",
        "..GGGGGGGGwwGG..",
        ".GGGGGGGGwwwGGG.",
        ".GGwGGGGwwwGGGG.",
        ".GGwwGGwwwGGGGG.",
        ".GGwwwwwwGGGGGG.",
        ".GGGwwwwGGGGGGG.",
        ".GGGGwwGGGGGGGG.",
        "..GGGGGGGGGGGG..",
        "..GGGGGGGGGGGG..",
        "...GGGGGGGGGG...",
        ".....GGGGGG.....",
        "................",
    ],
    [
        "................",
        ".....BBBBBB.....",
        "...BBBBBBBBBB...",
        "..BBBBBwwBBBBB..",
        "..BBBBBwwBBBBB..",
        ".BBBBBBBBBBBBBB.",
        ".BBBBBwwwBBBBBB.",
        ".BBBBBBwwBBBBBB.",
        ".BBBBBBwwBBBBBB.",
        ".BBBBBBwwBBBBBB.",
        ".BBBBBBwwBBBBBB.",
        "..BBBBwwwwBBBB..",
        "..BBBBBBBBBBBB..",
        "...BBBBBBBBBB...",
        ".....BBBBBB.....",
        "................",
    ],
    [
        "................",
        ".......kk.......",
        "......kYYk......",
        "......kYYk......",
        ".....kYYYYk.....",
        ".....kYkkYk.....",
        "....kYYkkYYk....",
        "....kYYkkYYk....",
        "...kYYYkkYYYk...",
        "...kYYYkkYYYk...",
        "..kYYYYYYYYYYk..",
        "..kYYYYkkYYYYk..",
        ".kYYYYYkkYYYYYk.",
        ".kYYYYYYYYYYYYk.",
        ".kkkkkkkkkkkkkk.",
        "................",
    ],
    [
        "................",
        ".....RRRRRR.....",
        "...RRRRRRRRRR...",
        "..RRRRRRRRRRRR..",
        "..RRwwRRRRwwRR..",
        ".RRRwwwRRwwwRRR.",
        ".RRRRwwwwwwRRRR.",
        ".RRRRRwwwwRRRRR.",
        ".RRRRRwwwwRRRRR.",
        ".RRRRwwwwwwRRRR.",
        ".RRRwwwRRwwwRRR.",
        "..RRwwRRRRwwRR..",
        "..RRRRRRRRRRRR..",
        "...RRRRRRRRRR...",
        ".....RRRRRR.....",
        "................",
    ],
]

PALETTE = [
    (0, 0, 0), (128, 0, 0), (0, 128, 0), (128, 128, 0),
    (0, 0, 128), (128, 0, 128), (0, 128, 128), (192, 192, 192),
    (128, 128, 128), (255, 0, 0), (0, 255, 0), (255, 255, 0),
    (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255),
]
INDEX = {"k": 0, "g": 8, "w": 15, "b": 4, "c": 6, "G": 2, "B": 12,
         "Y": 11, "R": 9, ".": 0}
MAGENTA = 13


def pack4(rows, transparent):
    """DIB pixel data, 4 bits per pixel, bottom-up rows."""
    out = bytearray()
    for row in reversed(rows):
        line = bytearray()
        for x in range(0, len(row), 2):
            a = transparent if row[x] == "." else INDEX[row[x]]
            b = transparent if row[x + 1] == "." else INDEX[row[x + 1]]
            line.append((a << 4) | b)
        while len(line) % 4:
            line.append(0)
        out += line
    return out


def palette():
    return b"".join(struct.pack("<BBBB", b, g, r, 0) for r, g, b in PALETTE)


def icon_image(scale):
    size = 16 * scale
    rows = ["".join(ICON[y // scale][x // scale] for x in range(size))
            for y in range(size)]
    xor = pack4(rows, 0)
    mask = bytearray()
    for row in reversed(rows):
        bits = bytearray()
        for x in range(0, size, 8):
            b = 0
            for i in range(8):
                if row[x + i] == ".":
                    b |= 0x80 >> i
            bits.append(b)
        while len(bits) % 4:
            bits.append(0)
        mask += bits
    header = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 4, 0,
                         len(xor) + len(mask), 0, 0, 16, 0)
    return size, header + palette() + bytes(xor) + bytes(mask)


def write_ico(path):
    images = [icon_image(1), icon_image(2)]
    out = bytearray(struct.pack("<HHH", 0, 1, len(images)))
    offset = 6 + 16 * len(images)
    for size, data in images:
        out += struct.pack("<BBBBHHII", size, size, 16, 0, 1, 4,
                           len(data), offset)
        offset += len(data)
    for _, data in images:
        out += data
    with open(path, "wb") as f:
        f.write(out)


def write_status(path):
    width = 16 * len(STATUS)
    rows = ["".join(cell[y] for cell in STATUS) for y in range(16)]
    pixels = pack4(rows, MAGENTA)
    info = struct.pack("<IiiHHIIiiII", 40, width, 16, 1, 4, 0, len(pixels),
                       0, 0, 16, 0)
    data = info + palette() + bytes(pixels)
    head = struct.pack("<2sIHHI", b"BM", 14 + len(data), 0, 0,
                       14 + 40 + 64)
    with open(path, "wb") as f:
        f.write(head + data)


def main():
    if len(sys.argv) != 3 or sys.argv[1] not in ("ico", "status"):
        sys.exit(__doc__)
    for cell in STATUS:
        assert len(cell) == 16 and all(len(r) == 16 for r in cell)
    if sys.argv[1] == "ico":
        write_ico(sys.argv[2])
    else:
        write_status(sys.argv[2])


if __name__ == "__main__":
    main()

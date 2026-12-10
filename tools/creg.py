#!/usr/bin/env python3
"""Dump a Windows 9x registry file (SYSTEM.DAT, USER.DAT) offline.

    python3 -I tools/creg.py [--codepage CP] FILE [KEYPREFIX]

Prints the keys whose path starts with KEYPREFIX (case-insensitive, no
root name: `Enum\\VIRTUAL`, `System\\CurrentControlSet\\Services\\Class`)
in the form of a REGEDIT4 export, without the header line. The names
and strings are decoded with CP (default cp1252; cp1250 for a Polish
Windows). The file can be copied out of a stopped disk image with
mcopy, as for docs/results/win98se-ct5880.

Layout of the file (CREG): a 20h-byte header (+8 offset of the first
RGDB block, +10h number of RGDB blocks), then the RGKN section at 20h
(+8 offset of the root key, relative to RGKN) with key entries of 1Ch
bytes: +0Ch parent, +10h first child, +14h next sibling (offsets
relative to RGKN, FFFFFFFFh = none), +18h key ID, +1Ah RGDB block
number. Each RGDB block (header 20h bytes, +4 size) holds the key
records: +0 record size, +4 key ID, +6 block number, +8 bytes used, +0Ch
name length, +0Eh number of values, then the name and the values (+0
type, +8 name length, +0Ah data length, then name and data). A record
with key ID FFFFh is free.
"""

import struct
import sys

NONE = 0xFFFFFFFF


def load(data):
    """Returns (root entry offset, {(block, id): (name, values)})."""
    if data[:4] != b'CREG':
        raise ValueError('not a CREG file')
    rgdb, = struct.unpack_from('<I', data, 8)
    nblocks, = struct.unpack_from('<H', data, 0x10)
    if data[0x20:0x24] != b'RGKN':
        raise ValueError('no RGKN section at 20h')
    root, = struct.unpack_from('<I', data, 0x28)
    recs = {}
    p = rgdb
    for _ in range(nblocks):
        if data[p:p + 4] != b'RGDB':
            raise ValueError(f'no RGDB block at {p:X}h')
        size, = struct.unpack_from('<I', data, p + 4)
        q, end = p + 0x20, p + size
        while q + 20 <= end:
            rsize, kid, blk, used, nlen, nval = struct.unpack_from(
                '<IHHIHH', data, q)
            if rsize == 0:
                break
            if kid != 0xFFFF and used:
                r = q + 20
                name = data[r:r + nlen]
                r += nlen
                values = []
                for _ in range(nval):
                    vtype, _, vn, vl = struct.unpack_from('<IIHH', data, r)
                    r += 12
                    values.append((data[r:r + vn], vtype,
                                   data[r + vn:r + vn + vl]))
                    r += vn + vl
                recs[(blk, kid)] = (name, values)
            q += rsize
        p = end
    return root, recs


def walk(data, recs, off, path, cp, out):
    """Appends (path, values) of the key at off and its siblings."""
    while off != NONE:
        a = 0x20 + off
        _, _, _, _, child, nxt, kid, blk = struct.unpack_from(
            '<IIIIIIHH', data, a)
        name, values = recs.get((blk, kid), (b'?', []))
        name = name.decode(cp, 'replace')
        p = path + '\\' + name if path else name
        out.append((p, values))
        if child != NONE:
            walk(data, recs, child, p, cp, out)
        off = nxt


def keys(data, cp='cp1252'):
    """All keys below the root as a list of (path, values)."""
    root, recs = load(data)
    _, _, _, _, child, _, _, _ = struct.unpack_from('<IIIIIIHH', data,
                                                    0x20 + root)
    out = []
    if child != NONE:
        walk(data, recs, child, '', cp, out)
    return out


def esc(s):
    return s.replace('\\', '\\\\').replace('"', '\\"')


def value_text(vtype, raw, cp):
    if vtype == 1:
        text = raw.rstrip(b'\0').decode(cp, 'replace')
        return f'"{esc(text)}"'
    if vtype == 4 and len(raw) == 4:
        return f"dword:{struct.unpack('<I', raw)[0]:08x}"
    if vtype == 3:
        return 'hex:' + ','.join(f'{b:02x}' for b in raw)
    return f'hex({vtype:x}):' + ','.join(f'{b:02x}' for b in raw)


def main(argv):
    cp = 'cp1252'
    if len(argv) > 2 and argv[1] == '--codepage':
        cp = argv[2]
        argv = argv[:1] + argv[3:]
    if len(argv) not in (2, 3):
        print(__doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        return 2
    with open(argv[1], 'rb') as f:
        data = f.read()
    prefix = argv[2].lower() if len(argv) == 3 else ''
    for path, values in keys(data, cp):
        if not path.lower().startswith(prefix):
            continue
        print(f'[{path}]')
        for name, vtype, raw in values:
            name = name.decode(cp, 'replace')
            key = f'"{esc(name)}"' if name else '@'
            print(f'{key}={value_text(vtype, raw, cp)}')
        print()
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))

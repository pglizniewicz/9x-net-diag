#!/usr/bin/env python3
"""Import gate and PE header check for Windows 95 compatibility.

Usage:
    python3 -I tools/check_imports.py [--objdump PROG] --allow LIST [--strict]
                                      [--verified APICHK_OUT] EXE

Reads `objdump -p` and `objdump -d` output of EXE and fails (exit 1) when:
  - the file is not a 32-bit i386 PE GUI program with subsystem version 4.0;
  - it has a TLS, bound-import or delay-import directory;
  - it imports a function that is not on the allow-list, or imports by
    ordinal without a `dll!#N` entry;
  - its code contains instructions a 486 does not have (CMOV, FCMOV,
    FCOMI, MMX, SSE, RDTSC). objdump decodes the code sections linearly,
    so the jump tables of switch statements that the Open Watcom C
    runtime keeps in its code come out as instructions too; a hit inside
    a run of at least two aligned dwords that all point into a code
    section is taken as such a table and not reported.

Allow-list format, one entry per line:
    dll!Function  [?]  # note
`?` marks an entry that has not been confirmed on a real Windows 95 RTM
installation. It is a warning, or an error with --strict. A file written by
tools/apichk.exe on Windows 95 (lines "dll!Function OK|MISSING") passed with
--verified removes the warning for every entry it reports as OK and turns a
MISSING report into an error.
"""
import argparse
import re
import struct
import subprocess
import sys

# Instructions that raise an invalid-opcode fault on an i486.
NOT_486 = re.compile(
    r"\b(cmov[a-z]+|fcmov[a-z]+|f[u]?comip?|emms|rdtsc|sysenter|"
    r"movq|movd|pxor|paddd|movaps|movups|xorps)\b|%mm[0-7]|%xmm[0-9]")


def load_allow(path):
    allow = {}
    with open(path, encoding="ascii") as f:
        for lineno, raw in enumerate(f, 1):
            line = raw.split("#", 1)[0].strip()
            if not line:
                continue
            parts = line.split()
            entry = parts[0]
            if "!" not in entry:
                sys.exit(f"{path}:{lineno}: expected dll!Function, got {entry!r}")
            dll, func = entry.split("!", 1)
            unverified = len(parts) > 1 and parts[1] == "?"
            allow[(dll.lower(), func)] = unverified
    return allow


def load_verified(path):
    status = {}
    with open(path, encoding="ascii", errors="replace") as f:
        for raw in f:
            parts = raw.split()
            if len(parts) >= 2 and "!" in parts[0]:
                dll, func = parts[0].split("!", 1)
                status[(dll.lower(), func)] = parts[1].upper()
    return status


def run(objdump, args, exe):
    res = subprocess.run([objdump] + args + [exe], capture_output=True,
                         text=True, check=False)
    if res.returncode != 0:
        sys.exit(f"{objdump} {' '.join(args)} failed: {res.stderr.strip()}")
    return res.stdout


def code_sections(path):
    """[(start VA, end VA, file bytes)] of the executable sections."""
    with open(path, "rb") as f:
        data = f.read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    nsec, optsize = struct.unpack_from("<2xH12xH", data, pe + 4)
    base = struct.unpack_from("<I", data, pe + 24 + 28)[0]
    out = []
    for i in range(nsec):
        off = pe + 24 + optsize + 40 * i
        vsize, va, rsize, raw = struct.unpack_from("<IIII", data, off + 8)
        flags = struct.unpack_from("<I", data, off + 36)[0]
        if flags & 0x20000000:                  # IMAGE_SCN_MEM_EXECUTE
            out.append((base + va, base + va + vsize,
                        data[raw:raw + min(vsize, rsize)]))
    return out


def points_to_code(sections, start, raw, va):
    """The dword at va (in the section at start) is a code address."""
    if va < start or va + 4 > start + len(raw):
        return False
    v = struct.unpack_from("<I", raw, va - start)[0]
    return any(s <= v < e for s, e, _ in sections)


def in_jump_table(sections, addr):
    """True when addr lies in a run of >= 2 aligned dwords that point into
    a code section."""
    for start, end, raw in sections:
        if not start <= addr < end:
            continue
        first = addr & ~3
        if not points_to_code(sections, start, raw, first):
            return False
        return (points_to_code(sections, start, raw, first - 4)
                or points_to_code(sections, start, raw, first + 4))
    return False


def parse_header(text):
    fields = {}
    for m in re.finditer(r"^(\w+)\s+([0-9a-fA-F]+)\b", text, re.MULTILINE):
        fields.setdefault(m.group(1), m.group(2))
    dirs = {}
    for m in re.finditer(r"^Entry ([0-9a-f]) ([0-9a-f]+) ([0-9a-f]+)", text, re.MULTILINE):
        dirs[int(m.group(1), 16)] = (int(m.group(2), 16), int(m.group(3), 16))
    return fields, dirs


def parse_imports(text):
    imports = []
    blocks = re.split(r"^\s*DLL Name: ", text, flags=re.MULTILINE)
    for block in blocks[1:]:
        lines = block.splitlines()
        dll = lines[0].strip().lower()
        dll = dll.removesuffix(".dll")
        for line in lines[1:]:
            if not line.strip():
                break
            # "\t000050bc  <none>  0001  CloseHandle"   (by name)
            # "\t000050bc     17  <none> <none>"         (by ordinal)
            m = re.match(r"^\s*([0-9a-f]{8})\s+(\S+)\s+(\S+)\s*(\S*)", line)
            if not m:
                continue
            ordinal, name = m.group(2), m.group(4)
            if ordinal != "<none>":
                imports.append((dll, "#" + ordinal))
            elif name and name != "<none>":
                imports.append((dll, name))
    return imports


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--objdump", default="mingw-objdump")
    ap.add_argument("--allow", required=True)
    ap.add_argument("--strict", action="store_true")
    ap.add_argument("--verified")
    ap.add_argument("--list", help="write the sorted dll!Function list here")
    ap.add_argument("exe")
    a = ap.parse_args()

    errors, warnings = [], []
    allow = load_allow(a.allow)
    verified = load_verified(a.verified) if a.verified else {}

    head = run(a.objdump, ["-p"], a.exe)
    if "file format pei-i386" not in head:
        errors.append("not a pei-i386 file")
    fields, dirs = parse_header(head)

    def expect(name, want):
        got = fields.get(name)
        if got is None or int(got, 16) != want:
            errors.append(f"{name} is {got}, expected {want:x}")

    expect("Magic", 0x10b)
    expect("Subsystem", 2)
    expect("MajorSubsystemVersion", 4)
    expect("MinorSubsystemVersion", 0)
    expect("SectionAlignment", 0x1000)
    expect("FileAlignment", 0x200)
    for idx, what in ((9, "TLS"), (0xb, "bound import"), (0xd, "delay import")):
        if dirs.get(idx, (0, 0)) != (0, 0):
            errors.append(f"{what} directory present: {dirs[idx]}")

    imports = parse_imports(head)
    if not imports:
        errors.append("no imports found (objdump output not understood)")
    dlls = sorted({d for d, _ in imports})
    if a.list:
        with open(a.list, "w", encoding="ascii") as f:
            f.writelines(f"{dll}!{func}\n" for dll, func in sorted(imports))
    for dll, func in imports:
        key = (dll, func)
        if key not in allow:
            errors.append(f"FORBIDDEN IMPORT {dll}!{func}")
            continue
        state = verified.get(key)
        if state == "MISSING":
            errors.append(f"MISSING ON WIN95 {dll}!{func} (from {a.verified})")
        elif allow[key] and state != "OK":
            warnings.append(f"unverified import {dll}!{func}")

    code = run(a.objdump, ["-d", "--no-show-raw-insn"], a.exe)
    sections = code_sections(a.exe)
    bad = set()
    for line in code.splitlines():
        m = NOT_486.search(line)
        if not m:
            continue
        va = re.match(r"^\s*([0-9a-f]+):", line)
        if va and in_jump_table(sections, int(va.group(1), 16)):
            continue
        bad.add(line.strip())
    for line in sorted(bad)[:20]:
        errors.append(f"non-486 instruction: {line}")

    if a.strict:
        errors.extend(warnings)
        warnings = []
    print(f"check_imports: {a.exe}: {len(imports)} imports from "
          f"{', '.join(dlls)}")
    for w in warnings:
        print(f"  warning: {w}")
    for e in errors:
        print(f"  error: {e}")
    if errors:
        print(f"check_imports: FAILED ({len(errors)} errors)")
        return 1
    print(f"check_imports: OK ({len(warnings)} unverified)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Source lint for Windows 95 / comctl32 4.00 compatibility.

Usage: python3 -I tools/check_source.py DIR...

Scans *.c, *.h and *.rc files for features that compile with modern
headers and run under Wine, but fail on Windows 95 RTM or pull in the C
runtime. Comments and string literals are ignored. Exit 1 on any finding.
"""
import os
import re
import sys

RULES = [
    (r"\bLVS_EX_\w+", "ListView extended styles need comctl32 4.70"),
    (r"\bLVM_SETEXTENDEDLISTVIEWSTYLE\b", "needs comctl32 4.70"),
    (r"\bInitCommonControlsEx\b", "needs comctl32 4.70; use InitCommonControls"),
    (r"\bPSH_MODELESS\b", "modeless sheets are not used"),
    (r"\bPSH_WIZARD97\b", "needs comctl32 5.80"),
    (r"\bCCM_SETVERSION\b", "needs comctl32 5.80"),
    (r"\bTVM_SETINSERTMARK\b", "needs comctl32 4.71"),
    (r"\bHWND_MESSAGE\b", "message-only windows need Windows 2000"),
    (r"\bDIALOGEX\b", "use plain DIALOG templates"),
    (r"sizeof\s*\(\s*(PROPSHEETHEADER|PROPSHEETPAGE)\w*\s*\)",
     "use SI_PSH_V1_SIZE / SI_PSP_V1_SIZE (comctl32 4.00 sizes)"),
    (r"sizeof\s*\(\s*OPENFILENAME\w*\s*\)", "use SI_OFN_400_SIZE"),
    (r"\bOSVERSIONINFOEX\w*\b", "GetVersionExA on Windows 95 takes OSVERSIONINFOA"),
    (r"\b(printf|sprintf|snprintf|fprintf|vsprintf|puts|fopen)\s*\(",
     "C runtime stdio; use wsprintfA / CreateFileA"),
    (r"\b(malloc|calloc|realloc|free)\s*\(", "C runtime heap; use mem_alloc"),
    (r"\b(memcpy|memset|memcmp|memmove|strcpy|strcat|strlen|strcmp)\s*\(",
     "C runtime; use strutil.h"),
    (r"\b(float|double)\b", "floating point pulls in the FP runtime"),
    (r"\b[A-Z][A-Za-z0-9]*[a-z0-9]W\s*\(", "wide-character API call"),
    (r"\bCoInitialize(Ex)?\s*\(", "ole32 is loaded dynamically only"),
]
COMPILED = [(re.compile(p), why) for p, why in RULES]


def strip(text):
    """Blank out comments and string/char literals, keep line numbers."""
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(c + " " * (j - i - 2) + c if j - i >= 2 else c)
            i = j
        else:
            out.append(c)
            i += 1
    return "".join(out)


def main():
    findings = 0
    for top in sys.argv[1:]:
        for root, _, files in os.walk(top):
            for name in sorted(files):
                if not name.lower().endswith((".c", ".h", ".rc")):
                    continue
                path = os.path.join(root, name)
                with open(path, encoding="latin-1") as f:
                    text = strip(f.read())
                for lineno, line in enumerate(text.splitlines(), 1):
                    for rx, why in COMPILED:
                        m = rx.search(line)
                        if m:
                            print(f"{path}:{lineno}: {m.group(0).strip()}: {why}")
                            findings += 1
    if findings:
        print(f"check_source: FAILED ({findings} findings)")
        return 1
    print("check_source: OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())

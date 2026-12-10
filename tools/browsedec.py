#!/usr/bin/env python3
"""List the browser datagrams (\\MAILSLOT\\BROWSE) of a pcap file.

    python3 -I tools/browsedec.py FILE.pcap

One line per frame: seconds since the first frame, source MAC, transport
(IP, NetBEUI, IPX with source and destination socket) and the browser
opcode, with the announced name or the election version and criteria.
IPX socket 0455 is NetBIOS over IPX, 0553 the mailslot socket of direct
hosting. For the captures of two VMs on one segment (docs/VERIFY.md item 22).
"""

import struct
import sys

OPS = {
    1: "HostAnnounce", 2: "AnnounceReq", 8: "Election", 9: "GetBackupReq",
    10: "GetBackupResp", 11: "BecomeBackup", 12: "DomainAnnounce",
    13: "MasterAnnounce", 15: "LocalMasterAnnounce",
}
SLOT = b"\\MAILSLOT\\BROWSE\x00"


def transport(d):
    """Transport name of one Ethernet frame, None for other frames."""
    etype = struct.unpack(">H", d[12:14])[0]
    if etype == 0x0800:
        return "IP"
    if etype == 0x8137:
        off = 14
    elif etype <= 1500 and d[14:16] == b"\xf0\xf0":
        return "NetBEUI"
    elif etype <= 1500 and d[14:16] == b"\xe0\xe0":
        off = 17
    elif etype <= 1500 and d[14:16] == b"\xff\xff":
        off = 14
    else:
        return None
    dsock = struct.unpack(">H", d[off + 16:off + 18])[0]
    ssock = struct.unpack(">H", d[off + 28:off + 30])[0]
    return f"IPX {ssock:04x}>{dsock:04x}"


def detail(d, k):
    """Name or election data after the opcode at d[k]."""
    op = d[k]
    if op in (1, 12, 15):
        return d[k + 6:k + 22].split(b"\x00")[0].decode("latin1")
    if op == 8 and len(d) >= k + 6:
        crit = struct.unpack("<I", d[k + 2:k + 6])[0]
        return f"ver {d[k + 1]} crit {crit:08x}"
    return ""


def main(path):
    with open(path, "rb") as f:
        f.read(24)
        t0 = None
        while True:
            h = f.read(16)
            if len(h) < 16:
                break
            ts, _, caplen, _ = struct.unpack("<IIII", h)
            d = f.read(caplen)
            if t0 is None:
                t0 = ts
            tr = transport(d) if len(d) >= 60 else None
            k = d.find(SLOT)
            if tr is None or k < 0 or len(d) <= k + len(SLOT):
                continue
            k += len(SLOT)
            op = OPS.get(d[k], str(d[k]))
            print(f"{ts - t0:6d} {d[6:12].hex(':')} {tr:<16} {op:<20} "
                  f"{detail(d, k)}")


if __name__ == "__main__":
    main(sys.argv[1])

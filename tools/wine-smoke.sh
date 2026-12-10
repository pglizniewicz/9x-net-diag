#!/bin/sh
# Wine smoke test for build/netdiag.exe.
#
# Wine does not reproduce Windows 9x (no Configuration Manager devnodes,
# no VxDs), so this checks that every path runs to the end and that
# missing data sources come out as "n/a" or "not checked" instead of a
# failure. The sockets of Wine are the sockets of the host, so the master
# browser steps run against the LAN of the host: with SMOKE_WORKGROUP set
# to a workgroup of that LAN they find its master browser.
#
# Uses its own prefix in .cache/wine so ~/.wine is not touched. Wine 11
# runs in wow64 mode; the 32-bit EXE runs in the 64-bit prefix.
#
# netdiag.exe runs with the Wine heap checks (Wine 11, dlls/ntdll/heap.c)
# of WINEDEBUG=warn+heap and of GlobalFlag 0x80 (FLG_HEAP_VALIDATE_ALL) in
# the Image File Execution Options key of netdiag.exe: tail bytes of used
# blocks, writes after free, double free. A line with ":heap:" in the
# .heap.log of a run fails the smoke test.
#
# The UI step draws on $DISPLAY; make smoke runs this script through
# tools/headless.sh, which gives it a display of its own.
#
# Usage: [SMOKE_WORKGROUP=NAME] tools/wine-smoke.sh [--no-ui]
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
EXE="$ROOT/build/netdiag.exe"
OUT="$ROOT/build"
export WINEPREFIX="$ROOT/.cache/wine"
export WINEDEBUG=-all
# A wineserver left from an earlier run keeps the display it started on.
wineserver -k 2>/dev/null
HEAPDEBUG=-all,err+heap,warn+heap
APPKEY='HKCU\Software\Wine\AppDefaults\netdiag.exe'
IFEOKEY='HKLM\Software\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\netdiag.exe'
WORKGROUP=${SMOKE_WORKGROUP:-WORKGROUP}
FAIL=0
UI=1
[ "${1:-}" = "--no-ui" ] && UI=0

pass() { echo "PASS  $1"; }
fail() { echo "FAIL  $1"; FAIL=1; }

# $1 = name, $2 = log of a run with WINEDEBUG=$HEAPDEBUG
heap_check() {
    if [ -s "$2" ]; then
        sed 's/^/      /' "$2"
    fi
    if grep -q ':heap:' "$2"; then
        fail "  $1: Wine heap messages in $2"
    else
        pass "  $1: no Wine heap messages"
    fi
}

# $1 = report file, $2 = extended regular expression, $3 = description
expect() {
    if grep -E -q "$2" "$1"; then
        pass "  $3"
    else
        fail "  $3: no line matching '$2' in $1"
    fi
}

if [ ! -f "$EXE" ]; then
    echo "missing $EXE; run make" >&2
    exit 1
fi
if [ ! -f "$WINEPREFIX/system.reg" ]; then
    echo "creating Wine prefix $WINEPREFIX"
    timeout 300 wineboot -i >/dev/null 2>&1
fi
wine reg add "$IFEOKEY" /v GlobalFlag /t REG_DWORD /d 0x80 /f >/dev/null 2>&1

# $1 = name, $2 = report file
run_report() {
    name=$1; file=$2
    log=${file%.txt}.heap.log
    rm -f "$file"
    WINEDEBUG="$HEAPDEBUG" timeout 180 wine "$EXE" /report "$(winepath -w "$file")" 2>"$log"
    rc=$?
    ok=0
    if [ $rc -ne 0 ]; then
        fail "$name: exit code $rc"
        ok=1
    elif ! grep -q '^\[Checks\]' "$file" 2>/dev/null \
         || ! grep -q '^\[System\]' "$file"; then
        fail "$name: no [Checks] or [System] section in $file"
        ok=1
    else
        pass "$name: $file"
    fi
    heap_check "$name" "$log"
    return $ok
}

# UI: start the property sheet in a Wine virtual desktop and let
# build/uiprobe.exe (same desktop) open the tabs during the first run of
# the checks, wait for its end, dump the window tree of every tab,
# capture each tab and the Details and Properties sheets with GDI, run
# the checks again and close it. Runs as Windows 98 with the registry
# fixture of step 2, so that the adapter tree has items. On the display
# of a locked desktop session of the host the compositor draws no window
# and every capture is black; the step warns about a black capture.
# Screenshots of the host display are not used: KDE/Wayland refuses them
# without user consent.
run_ui() {
    PROBE="$ROOT/build/uiprobe.exe"
    UILOG="$OUT/wine-ui.heap.log"
    rm -f "$OUT"/uiprobe.txt "$OUT"/tab*.bmp "$OUT"/props.bmp "$OUT"/details.bmp \
          "$OUT"/wine-ui-*.png "$UILOG"
    if [ ! -f "$PROBE" ]; then
        fail "UI: $PROBE missing (make build/uiprobe.exe)"
    else
        # The desktop's explorer.exe starts netdiag.exe; both write to
        # $UILOG.
        WINEDEBUG="$HEAPDEBUG" timeout 400 wine explorer /desktop=netdiag,800x600 "$EXE" 2>"$UILOG" &
        pid=$!
        # explorer returns at once when the desktop exists; wait for the
        # probe to write its last line.
        timeout 380 wine explorer /desktop=netdiag,800x600 "$PROBE" "$(winepath -w "$OUT")"
        i=0
        while [ $i -lt 360 ] && ! grep -q '^closed:' "$OUT/uiprobe.txt" 2>/dev/null; do
            sleep 1; i=$((i + 1))
        done
        if grep -q '^closed: yes' "$OUT/uiprobe.txt" 2>/dev/null \
           && grep -q '^run: ended' "$OUT/uiprobe.txt" \
           && grep -q '^refresh: sheet alive, run ended' "$OUT/uiprobe.txt"; then
            pass "UI: $OUT/uiprobe.txt"
        else
            fail "UI: sheet not found, run not ended or not closed (see $OUT/uiprobe.txt)"
        fi
        for sheet in details props; do
            if grep -q "^$sheet sheet " "$OUT/uiprobe.txt" 2>/dev/null; then
                pass "  $sheet sheet"
            else
                fail "  $sheet sheet not opened"
            fi
        done
        if grep -q '^tabs visited during the run: yes' "$OUT/uiprobe.txt"; then
            pass "  tabs opened during the run"
        else
            fail "  tabs not opened during the run"
        fi
        for b in "$OUT"/tab*.bmp "$OUT"/props.bmp "$OUT"/details.bmp; do
            if [ ! -f "$b" ] || ! command -v magick >/dev/null 2>&1; then
                continue
            fi
            magick "$b" "$OUT/wine-ui-$(basename "$b" .bmp).png"
            if [ "$(magick "$b" -format '%[fx:maxima]' info:)" = 0 ]; then
                echo "WARN    $(basename "$b"): black capture (locked host session, or the window was not shown)"
            fi
        done
        wineserver -k 2>/dev/null
        wait $pid 2>/dev/null
        heap_check "UI" "$UILOG"
    fi
}

# 1. Windows NT version (the default of Wine): the 9x registry checks are
#    not run, the socket checks are.
if run_report "report" "$OUT/wine-report.txt"; then
    R="$OUT/wine-report.txt"
    expect "$R" '^Network adapter=Info: Not checked: not Windows 9x' "adapter check skipped on NT"
    expect "$R" '^Protocols=Info: TCP/IP works' "Winsock and a UDP socket"
    expect "$R" '^IP address=OK: ' "an address of the host"
    expect "$R" '^Master browser=Info: Not checked' "no 9x workgroup on NT"
    expect "$R" '^(Gateway|DNS|WINS)=' "gateway, DNS and WINS rows"
    expect "$R" '^Winsock=' "Winsock description"
    expect "$R" '^IP\.Source=GetAdaptersInfo' "addresses from IPHLPAPI"
    expect "$R" '^File\.wsock32\.dll=' "wsock32.dll file version"
    expect "$R" '^Registry\.ConfigManager=[0-9]+ devnodes' "devnodes of Wine in HKEY_DYN_DATA"
    expect "$R" '^Process\.[0-9]+=.*netdiag\.exe \(PID 0x' "netdiag.exe in the process list"
    expect "$R" '^NetDiag report 2' "report format 2"
    expect "$R" '^\[Tree\]' "tree section"
    # /open with /report reads the report and writes it again unchanged
    R2="$OUT/wine-reopen.txt"
    rm -f "$R2"
    timeout 60 wine "$EXE" /open "$(winepath -w "$R")" /report "$(winepath -w "$R2")"
    rc=$?
    if [ $rc -eq 0 ] && cmp -s "$R" "$R2"; then
        pass "report read back and written again unchanged"
    else
        fail "report read back: exit code $rc, $R2 differs from $R"
    fi
    timeout 60 wine "$EXE" /open "$(winepath -w "$ROOT/README.md")" /report "$(winepath -w "$R2")"
    rc=$?
    if [ $rc -eq 5 ]; then
        pass "a file that is not a report: exit code 5"
    else
        fail "a file that is not a report: exit code $rc, not 5"
    fi
fi

# 2. Windows 98 with the network registry of tests/wine/win9x-net.reg.
#    The fixture keys are deleted afterwards; the step is not run and
#    fails when the prefix already has one of them. Wine has an empty
#    Services\VxD\MSTCP key of its own, so only the VxD keys of the
#    fixture are deleted; reg.exe of Wine does not reach HKEY_DYN_DATA,
#    the devnode of the fixture is deleted with a .reg file.
FIXKEYS='HKLM\Enum
HKLM\System\CurrentControlSet\Services\Class
HKLM\System\CurrentControlSet\Services\VxD\VNETSUP
HKLM\Network'
clean=1
echo "$FIXKEYS" | while read -r k; do
    wine reg query "$k" >/dev/null 2>&1 && exit 1
    true
done || clean=0
if [ $clean -eq 0 ]; then
    fail "report with 9x registry: the prefix already has one of the fixture keys"
else
    wine reg add "$APPKEY" /v Version /d win98 /f >/dev/null 2>&1
    REG="$OUT/win9x-net.reg"
    sed "s/\"Workgroup\"=\"WORKGROUP\"/\"Workgroup\"=\"$WORKGROUP\"/" \
        "$ROOT/tests/wine/win9x-net.reg" > "$REG"
    timeout 60 wine regedit /S "$(winepath -w "$REG")" >/dev/null 2>&1
    if run_report "report with 9x registry, workgroup $WORKGROUP" \
            "$OUT/wine-report-win9x.txt"; then
        R="$OUT/wine-report-win9x.txt"
        expect "$R" '^OS\.Family=Windows 9x' "Windows 9x platform"
        expect "$R" '^Registry\.Adapters=2' "card and Dial-Up Adapter"
        expect "$R" '^Network adapter=OK: Realtek RTL8029\(AS\) PCI Ethernet NIC' "card with a started devnode"
        expect "$R" '^Devnode=C29A5E10' "devnode of the card"
        expect "$R" '^Adapter\[1\]=Dial-Up Adapter: .*\(virtual\)' "Dial-Up Adapter is virtual"
        expect "$R" '^Protocols=OK: TCP/IP \+ Client for Microsoft Networks, workgroup ' "binding chain card -> TCP/IP -> VREDIR"
        expect "$R" '^Setting=obtain an IP address automatically \(DHCP\)' "DHCP setting from NetTrans"
        expect "$R" '^VNETSUP\.Workgroup=' "VNETSUP rows"
        # report sections are named by registry key, not by description
        CARD='PCI\\VEN_10EC&DEV_8029&SUBSYS_00000000&REV_00\\BUS_00&DEV_0B&FUNC_00'
        expect "$R" "^\\[$CARD / General\\]" "adapter node"
        expect "$R" "^\\[$CARD / MSTCP\\\\0000 / Bindings\\]" "TCP/IP below the card"
        expect "$R" "^\\[$CARD / MSTCP\\\\0000 / VREDIR\\\\0000 / General\\]" "client below TCP/IP"
        expect "$R" '^Config\.Mode=DHCP' "TCP/IP page of the card"
        # Wine has no "Microsoft Network" provider for WNetOpenEnum
        expect "$R" '^BrowseList\.Result=WNetOpenEnum \(Entire Network\): ' "browse list asked from Windows"
        expect "$R" '^Master browser=(OK|Info|Warning|Error): ' "master browser check ran"
        expect "$R" '^Query\..*<1D>\.To=' "name query sent"
        expect "$R" '^Computers=' "Computers row of the Browsing section"
        expect "$R" '^\[Computers\]' "Computers section"
        if [ "$WORKGROUP" != WORKGROUP ]; then
            expect "$R" '^Master\.Address=' "master browser of $WORKGROUP found"
            expect "$R" '^Master\.Session=.*<20>: accepted' "session to the master"
            expect "$R" '^Master\.SMB\.Dialect=' "SMB dialect of the master"
        fi
    fi
    [ $UI -eq 1 ] && run_ui
    echo "$FIXKEYS" | while read -r k; do
        wine reg delete "$k" /f >/dev/null 2>&1
    done
    wine reg delete 'HKLM\System\CurrentControlSet\Services\VxD\MSTCP' \
        /v EnableDNS /f >/dev/null 2>&1
    printf 'REGEDIT4\r\n\r\n[-HKEY_DYN_DATA\\Config Manager\\Enum\\C29A5E10]\r\n' \
        > "$OUT/win9x-net-del.reg"
    timeout 60 wine regedit /S "$(winepath -w "$OUT/win9x-net-del.reg")" >/dev/null 2>&1
    wine reg delete "$APPKEY" /f >/dev/null 2>&1
fi

wine reg delete "$IFEOKEY" /f >/dev/null 2>&1

[ $FAIL -eq 0 ] && echo "wine-smoke: OK" || echo "wine-smoke: FAILED"
exit $FAIL

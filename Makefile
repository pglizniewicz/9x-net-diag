# NetDiag build (GNU make on Linux, Open Watcom v2 cross-compiler).
#
#   make toolchain   download the pinned Open Watcom snapshot to .cache/watcom
#                    (a symlink to a shared copy works as well)
#   make             build build/netdiag.exe and run the import and source checks
#   make smoke       run the Wine smoke test on a display of its own
#                    (tools/headless.sh: the headless.sh of 86box-vm-tools,
#                    kwin_wayland with a virtual output)
#   make gate-selftest  check that the import gate rejects a forbidden import
#   make hosttest    build and run the packet parser tests with the host
#                    gcc, ASan and UBSan
#   make analyze     gcc -fanalyzer on the code of the host tests and, with
#                    the MinGW gcc, on the Win32 code
#   make lint        ruff on tools/*.py, shellcheck on tools/*.sh
#   make cppcheck    cppcheck on all C sources
#   make clean

WATCOM  ?= $(CURDIR)/.cache/watcom
export WATCOM
export PATH := $(WATCOM)/binl64:$(PATH)

OBJDUMP ?= mingw-objdump
PYTHON  ?= python3

CC      = wcc386
RC      = wrc
LD      = wlink

# -bt=nt   Win32 target            -4r   i486 code, register convention
# -s       no stack probes         -os   optimize for size
# -fpi87   no FP emulator (the code uses no floating point)
# -wx -we  all warnings, warnings are errors
# -zp8     MSVC default structure alignment (Win32 headers)
CFLAGS  = -q -bt=nt -4r -s -os -fpi87 -wx -we -d0 -zp8
DEFS    = -DWIN32_LEAN_AND_MEAN -DSTRICT -DWINVER=0x0400 \
          -D_WIN32_WINNT=0x0400 -D_WIN32_IE=0x0300
INCS    = -i=src -i=res -i=$(WATCOM)/h -i=$(WATCOM)/h/nt

SRCS    = main.c strutil.c model.c report.c repfile.c station.c sysinfo.c checks.c netapi.c nbt.c \
          reg.c netreg.c ipinfo.c browse.c lana.c cmalloc.c neres.c regnav.c \
          settings.c ui_main.c ui_props.c ui_util.c
OBJS    = $(SRCS:%.c=obj/%.obj)
LIBS    = version

EXE     = build/netdiag.exe

.PHONY: analyze apichk all check cppcheck check-imports check-source gate-selftest \
        hosttest lint smoke toolchain clean FORCE

all: $(EXE) check

toolchain:
	tools/get-watcom.sh

obj build:
	mkdir -p $@

obj/%.obj: src/%.c | obj
	@test -x $(WATCOM)/binl64/wcc386 || { echo "Open Watcom missing: run 'make toolchain'"; exit 1; }
	$(CC) $(CFLAGS) $(DEFS) $(INCS) -ad=obj/$*.d -adt=$@ -add=$< -fo=$@ $<

res/netdiag.ico: tools/mkicon.py
	$(PYTHON) -I tools/mkicon.py ico $@

res/status.bmp: tools/mkicon.py
	$(PYTHON) -I tools/mkicon.py status $@

obj/netdiag.res: res/netdiag.rc res/resource.h res/netdiag.ico res/status.bmp | obj
	$(RC) -q -r -bt=nt -i=res -i=$(WATCOM)/h/nt -fo=$@ res/netdiag.rc

obj/netdiag.lnk: Makefile | obj
	{ echo "system nt_win"; \
	  echo "name $(EXE)"; \
	  echo "option quiet"; \
	  echo "option map=build/netdiag.map"; \
	  echo "option eliminate"; \
	  echo "option stack=64k"; \
	  echo "runtime windows=4.0"; \
	  echo "option resource=obj/netdiag.res"; \
	  for o in $(OBJS); do echo "file $$o"; done; \
	  for l in $(LIBS); do echo "library $$l"; done; \
	} > $@

$(EXE): $(OBJS) obj/netdiag.res obj/netdiag.lnk | build
	$(LD) @obj/netdiag.lnk

check: check-imports check-source

check-imports: $(EXE)
	$(PYTHON) -I tools/check_imports.py --objdump $(OBJDUMP) \
	    --allow tools/allowed-imports.txt --list build/netdiag.imports $(EXE) \
	    || { rm -f $(EXE); exit 1; }

check-source:
	$(PYTHON) -I tools/check_source.py src res || { rm -f $(EXE); exit 1; }

# The gate must reject an import that is not on the allow-list.
gate-selftest: | obj build
	$(CC) $(CFLAGS) $(DEFS) $(INCS) -fo=obj/forbidden.obj tests/forbidden.c
	$(LD) option quiet system nt_win name build/forbidden.exe file obj/forbidden.obj
	@if $(PYTHON) -I tools/check_imports.py --objdump $(OBJDUMP) \
	        --allow tools/allowed-imports.txt build/forbidden.exe; then \
	    echo "gate-selftest: FAILED, the forbidden import was accepted"; exit 1; \
	else \
	    echo "gate-selftest: OK, the forbidden import was rejected"; \
	fi

# The packet code (nbt.c) has no Win32 call beyond the few that
# tests/host/win32_host.c provides on the C library.
# The tests run with AddressSanitizer and UndefinedBehaviorSanitizer
# (packages libasan and libubsan); the first error ends the test with
# exit 1. "make hosttest HOSTSAN=" builds them without the sanitizers.
HOSTCC     ?= gcc
HOSTSAN    ?= -fsanitize=address,undefined -fno-sanitize-recover=all \
              -fno-omit-frame-pointer
HOSTCFLAGS  = -std=c89 -pedantic -Wall -Wextra -Werror -g $(HOSTSAN) -Itests/host -Isrc
# Without it the leak reports of LeakSanitizer have no call stack.
export ASAN_OPTIONS ?= fast_unwind_on_malloc=0
HOSTLIB     = src/strutil.c tests/host/win32_host.c
HOSTDEPS    = src/strutil.h src/netdiag.h tests/host/windows.h build/host/cflags

# The compiler and flags of the host tests; the tests are built again
# when they change (for example with HOSTSAN=).
build/host/cflags: FORCE
	mkdir -p build/host
	echo '$(HOSTCC) $(HOSTCFLAGS)' | cmp -s - $@ || echo '$(HOSTCC) $(HOSTCFLAGS)' > $@

# Packets that tests/nbtprobe.c captured on a LAN (NBTPROBE_DUMP); they
# hold the names and MAC addresses of that LAN and are not in the
# repository. Without them nbt_test checks only its own packets.
PACKETS    ?= .cache/lan

# Reports of the VMs (format 1 and 2) and of the Wine smoke test, not in
# the repository either.
REPORTS    ?= $(wildcard .cache/vm/*.txt .cache/vm/*/*.TXT build/wine-report*.txt)

hosttest: build/host/nbt_test build/host/report_test
	build/host/nbt_test $(wildcard $(PACKETS)/*.bin)
	build/host/report_test $(REPORTS)

build/host/report_test: tests/report_test.c src/report.c src/model.c src/report.h src/model.h $(HOSTLIB) $(HOSTDEPS)
	mkdir -p build/host
	$(HOSTCC) $(HOSTCFLAGS) -o $@ tests/report_test.c src/report.c src/model.c $(HOSTLIB)

build/host/nbt_test: tests/nbt_test.c src/nbt.c src/nbt.h $(HOSTLIB) $(HOSTDEPS)
	mkdir -p build/host
	$(HOSTCC) $(HOSTCFLAGS) -o $@ tests/nbt_test.c src/nbt.c $(HOSTLIB)

# Probe of real NetBIOS name servers, browsers and SMB servers from the
# host with the packet code of NetDiag (tests/nbtprobe.c); not a test.
build/host/nbtprobe: tests/nbtprobe.c src/nbt.c src/nbt.h $(HOSTLIB) $(HOSTDEPS)
	mkdir -p build/host
	$(HOSTCC) -std=c99 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -g $(HOSTSAN) \
	    -Itests/host -Isrc -o $@ tests/nbtprobe.c src/nbt.c $(HOSTLIB)

# The gcc static analyzer, one file at a time; a finding is an error.
# Two runs: the host gcc on the sources of the host tests, and the MinGW
# gcc (packages mingw32-gcc and mingw32-headers) with the Win32 headers on
# the code that wcc386 -bt=nt builds. The second run uses the defines of
# the Watcom build and -funsigned-char, the char type of wcc386.
# -Wno-missing-field-initializers: the tables leave trailing fields out
# (zero). The analyzer stops on many paths of the larger files
# (-Wanalyzer-too-complex lists them), so a clean run does not cover
# every path.
WARNFLAGS    = -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes -Wmissing-prototypes \
               -Wold-style-definition -Wwrite-strings -Wpointer-arith -Wundef \
               -Wnull-dereference -Wduplicated-cond -Wduplicated-branches -Wlogical-op \
               -Wjump-misses-init -Wvla -Wredundant-decls -Wnested-externs \
               -Wimplicit-fallthrough
ANALYZEFLAGS = -std=c89 -pedantic $(WARNFLAGS) -fanalyzer -Itests/host -Isrc
ANALYZE_SRCS = src/nbt.c src/report.c src/model.c $(HOSTLIB) $(wildcard tests/*_test.c)
W32CC        ?= i686-w64-mingw32-gcc
W32ANALYZEFLAGS = -std=c89 -pedantic $(WARNFLAGS) -Wno-missing-field-initializers \
                  -fanalyzer -funsigned-char $(DEFS) -Isrc -Ires
# wcc386 -bt=nt: NetDiag, the probes and the gate self-test program.
W32_SRCS     = $(wildcard src/*.c) tools/apichk.c tests/uiprobe.c tests/ifprobe.c \
               tests/ncbprobe.c \
               tests/forbidden.c
ANALYZE_OK   = $(ANALYZE_SRCS:%.c=obj/analyze/host/%.ok) $(W32_SRCS:%.c=obj/analyze/w32/%.ok)

analyze: $(ANALYZE_OK)

obj/analyze/host/%.ok: %.c
	mkdir -p $(dir $@)
	$(HOSTCC) $(ANALYZEFLAGS) -MMD -MP -MF obj/analyze/host/$*.d -MT $@ -c -o /dev/null $<
	touch $@

obj/analyze/w32/%.ok: %.c
	mkdir -p $(dir $@)
	$(W32CC) $(W32ANALYZEFLAGS) -MMD -MP -MF obj/analyze/w32/$*.d -MT $@ -c -o /dev/null $<
	touch $@

lint:
	ruff check --no-cache tools/
	shellcheck tools/*.sh

# cppcheck, one run per compiler and target; a finding is an error.
# Suppressed everywhere: variableScope (the code declares its variables
# at the top of a block). In the Win32 run: lstrlenACalled,
# lstrcpynACalled and lstrcatACalled (strsafe.h is not on Windows 95).
# tools/cppcheck.cfg declares mem_alloc, mem_realloc and mem_free.
CPPCHECK      ?= cppcheck
CPPCHECKFLAGS  = -q --std=c89 --check-level=exhaustive --inline-suppr --error-exitcode=1 \
                 --enable=warning,style,performance,portability --suppress=variableScope \
                 --library=tools/cppcheck.cfg --template=gcc
CPPCHECK_W32  = $(W32_SRCS)
# Host gcc: the host tests.
CPPCHECK_HOST = $(wildcard tests/*_test.c) tests/host/win32_host.c

cppcheck:
	$(CPPCHECK) $(CPPCHECKFLAGS) --platform=win32A --funsigned-char --library=windows \
	    --suppress=lstrlenACalled --suppress=lstrcpynACalled --suppress=lstrcatACalled \
	    $(DEFS) -Isrc -Ires $(CPPCHECK_W32)
	$(CPPCHECK) $(CPPCHECKFLAGS) --platform=native \
	    -Itests/host -Isrc $(CPPCHECK_HOST)

# Runs on the target Windows 95 machine to verify the allow-list; built
# without the C runtime (own entry point, kernel32 only).
apichk: build/apichk.exe build/ALLOWED.TXT
build/ALLOWED.TXT: tools/allowed-imports.txt | build
	cp tools/allowed-imports.txt $@
build/apichk.exe: tools/apichk.c | obj build
	$(CC) $(CFLAGS) $(DEFS) $(INCS) -zl -fo=obj/apichk.obj tools/apichk.c
	$(LD) option quiet format windows nt runtime console=4.0 name $@ \
	    option start=_apichk_start option nodefaultlibs \
	    libpath $(WATCOM)/lib386/nt library kernel32 file obj/apichk.obj

# Test helper for the Wine smoke test; not shipped, not import-gated.
build/uiprobe.exe: tests/uiprobe.c | obj build
	$(CC) -q -bt=nt -4r -zp8 -i=$(WATCOM)/h -i=$(WATCOM)/h/nt -fo=obj/uiprobe.obj tests/uiprobe.c
	$(LD) option quiet system nt_win name $@ file obj/uiprobe.obj

# Prints the adapter descriptions of IPHLPAPI.DLL byte by byte, on a
# Windows 98 VM; not shipped, not import-gated. Same flags as NetDiag, so
# it reads IP_ADAPTER_INFO with the same layout.
build/ifprobe.exe: tests/ifprobe.c | obj build
	$(CC) $(CFLAGS) $(DEFS) $(INCS) -fo=obj/ifprobe.obj tests/ifprobe.c
	$(LD) option quiet system nt_win name $@ file obj/ifprobe.obj

# NetBIOS (NCB) probe: LANAs, local name tables, the master browser per
# transport; on a Windows 9x VM. Not shipped, not import-gated.
build/ncbprobe.exe: tests/ncbprobe.c | obj build
	$(CC) $(CFLAGS) $(DEFS) $(INCS) -fo=obj/ncbprobe.obj tests/ncbprobe.c
	$(LD) option quiet system nt_win name $@ file obj/ncbprobe.obj

smoke: all build/uiprobe.exe
	tools/headless.sh tools/wine-smoke.sh

clean:
	rm -rf obj build

-include $(wildcard obj/*.d)
-include $(ANALYZE_OK:.ok=.d)

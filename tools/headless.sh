#!/bin/sh
# Runs a command on a display of its own through the headless.sh of
# 86box-vm-tools (https://github.com/pglizniewicz/86box-vm-tools), in
# $BOX86_HOME/tools (default ~/sw/86box/tools). The comment there says
# how its KWin is kept apart from the desktop session. The output of
# that KWin goes to build/headless-kwin.log.
#
# Usage: tools/headless.sh COMMAND [ARG...]
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)
SHARED="${BOX86_HOME:-$HOME/sw/86box}/tools/headless.sh"

if [ ! -x "$SHARED" ]; then
    echo "headless: $SHARED not found" >&2
    exit 2
fi
mkdir -p "$ROOT/build"
HEADLESS_LOG="$ROOT/build/headless-kwin.log" exec "$SHARED" "$@"

#!/bin/sh
# Runs a command on a display of its own: kwin_wayland with a virtual
# output (no window on the screen of the host) and a rootless Xwayland,
# whose DISPLAY the command gets. The windows of the command do not
# depend on the desktop session of the host, so GDI captures in Wine
# show the windows also while the session is locked.
#
# kwin_wayland starts the session program without arguments, so the
# command goes to a script in build/ that kwin_wayland runs as the
# session; the exit code of the command comes back through a file next
# to that script.
#
# Usage: tools/headless.sh COMMAND [ARG...]
set -u

ROOT=$(cd "$(dirname "$0")/.." && pwd)

if [ $# -eq 0 ]; then
    echo "usage: $0 COMMAND [ARG...]" >&2
    exit 2
fi
if ! command -v kwin_wayland >/dev/null 2>&1; then
    echo "headless: kwin_wayland not found (Fedora package kwin)" >&2
    exit 2
fi

mkdir -p "$ROOT/build"
SESSION=$(mktemp "$ROOT/build/headless-XXXXXX.sh") || exit 2
RC="$SESSION.rc"
LOG="$ROOT/build/headless-kwin.log"
trap 'rm -f "$SESSION" "$RC"' EXIT

# Single-quotes $1 for sh.
q() {
    printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

{
    echo '#!/bin/sh'
    echo "cd $(q "$PWD") || exit 2"
    cmd=''
    for a in "$@"; do
        cmd="$cmd $(q "$a")"
    done
    echo "$cmd >&3 2>&4"
    echo "echo \$? > $(q "$RC")"
} > "$SESSION"
chmod +x "$SESSION"

# The command writes to fd 3 and 4, the stdout and stderr of this script;
# the output of kwin_wayland goes to $LOG.
env -u DISPLAY -u WAYLAND_DISPLAY \
    kwin_wayland --virtual --xwayland --socket "wayland-headless-$$" \
                 --width 1024 --height 768 \
                 --exit-with-session "$SESSION" 3>&1 4>&2 >"$LOG" 2>&1
kwin=$?

if [ ! -s "$RC" ]; then
    echo "headless: the command did not run (kwin_wayland exit $kwin, see $LOG)" >&2
    exit 2
fi
exit "$(cat "$RC")"

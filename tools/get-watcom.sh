#!/bin/sh
# Download and unpack the pinned Open Watcom v2 snapshot into .cache/watcom.
# Usage: tools/get-watcom.sh   (run from the project root)
set -eu

TAG=2026-10-01-Build
URL="https://github.com/open-watcom/open-watcom-v2/releases/download/$TAG/ow-snapshot.tar.xz"
ROOT=$(cd "$(dirname "$0")/.." && pwd)
DL="$ROOT/.cache/dl"
DEST="$ROOT/.cache/watcom"
SUMFILE="$ROOT/tools/watcom.sha256"
TARBALL="$DL/ow-snapshot-$TAG.tar.xz"

if [ -x "$DEST/binl64/wcc386" ]; then
    echo "Open Watcom already present in $DEST"
    exit 0
fi

mkdir -p "$DL"
if [ ! -f "$TARBALL" ]; then
    echo "Downloading $URL"
    curl -fL --retry 3 -o "$TARBALL.part" "$URL"
    mv "$TARBALL.part" "$TARBALL"
fi

SUM=$(sha256sum "$TARBALL" | cut -d' ' -f1)
if [ -f "$SUMFILE" ]; then
    WANT=$(cut -d' ' -f1 "$SUMFILE")
    if [ "$SUM" != "$WANT" ]; then
        echo "sha256 mismatch for $TARBALL" >&2
        echo "  expected $WANT" >&2
        echo "  got      $SUM" >&2
        exit 1
    fi
else
    echo "$SUM  ow-snapshot-$TAG.tar.xz" > "$SUMFILE"
    echo "Recorded sha256 in $SUMFILE"
fi

# The snapshot may or may not have a single top-level directory.
FIRST=$(tar -tJf "$TARBALL" | head -n 1)
STRIP=0
case "$FIRST" in
    rel/*|./rel/*) STRIP=1 ;;
esac
mkdir -p "$DEST"
tar -xJf "$TARBALL" -C "$DEST" --strip-components=$STRIP
if [ ! -x "$DEST/binl64/wcc386" ]; then
    echo "binl64/wcc386 not found after unpacking; layout differs, inspect $DEST" >&2
    exit 1
fi
echo "Open Watcom unpacked to $DEST"

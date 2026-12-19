#!/bin/sh
# Build libghostty-vt 1.0.2 as a static library for the host (Linux dev).
# Mirrors scripts/build-ghostty-vt.ps1 (Windows CI). Requires zig 0.17.0
# on PATH or in $ZIG. Output: build/ghostty-vt/lib/libghostty-vt.a
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
work="$root/build/ghostty-vt"
mkdir -p "$work"
cd "$work"

fetch() { # url sha256 dest
    if [ ! -f "$3" ]; then curl -fsSL -o "$3" "$1"; fi
    echo "$2  $3" | sha256sum -c -
}
fetch https://release.files.ghostty.org/libghostty-vt/1.0.2/libghostty-vt-1.0.2.tar.gz \
    1dcafa8a3357f3a6bbf4f2696e61de611400c5469518716793dfffd35f008b3e \
    libghostty-vt-1.0.2.tar.gz
fetch https://release.files.ghostty.org/libghostty-vt/1.0.2/libghostty-vt-1.0.2-deps.tar.gz \
    c56156dbea82fdf71f13bf0d704cdf4393b6a04208d7f9691e0d7f60c7f9ca4d \
    libghostty-vt-1.0.2-deps.tar.gz
[ -d libghostty-vt-1.0.2 ] || tar xzf libghostty-vt-1.0.2.tar.gz
[ -d libghostty-vt-1.0.2-deps ] || tar xzf libghostty-vt-1.0.2-deps.tar.gz

ZIG=${ZIG:-zig}
export ZIG_GLOBAL_CACHE_DIR="$PWD/zig-global-cache"
cd libghostty-vt-1.0.2
"$ZIG" build \
    -Demit-lib-vt \
    -Demit-xcframework=false \
    -Doptimize=ReleaseFast \
    -Dversion-string=1.0.2 \
    -Dvt-features=+search,+selection,+input_encode,+kitty_graphics \
    --prefix "$work" \
    --cache-dir "$work/zig-cache" \
    --system "$work/libghostty-vt-1.0.2-deps"
echo "libghostty-vt built: $work/lib/libghostty-vt.a"

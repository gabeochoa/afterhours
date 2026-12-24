#!/bin/sh
# Build, link and run tools/backend_consumer_sweep.cpp per backend.
# Usage: sh tools/backend_consumer_sweep.sh [NONE|RAYLIB|SOKOL ...]
# No arguments runs all three. macOS, because that is where CI and the
# sokol Metal backend live; RAYLIB_PREFIX and BREW_PREFIX override brew.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${SWEEP_OUT:-$(mktemp -d)}
mkdir -p "$OUT/include"
ln -sfn "$ROOT" "$OUT/include/afterhours"
BREW_PREFIX=${BREW_PREFIX:-$(brew --prefix)}
RAYLIB_PREFIX=${RAYLIB_PREFIX:-$(brew --prefix raylib)}
BACKENDS=${*:-"NONE RAYLIB SOKOL"}
for backend in $BACKENDS; do
  echo "== backend consumer sweep: $backend"
  common="-std=c++20 -Wall -Wextra -DAFTER_HOURS_USE_$backend -isystem $OUT/include -isystem $ROOT/vendor -isystem $BREW_PREFIX/include"
  case $backend in
    NONE)
      # shellcheck disable=SC2086
      clang++ $common "$ROOT/tools/backend_consumer_sweep.cpp" \
        "$ROOT/src/plugins/files.cpp" -o "$OUT/sweep_NONE"
      ;;
    RAYLIB)
      # shellcheck disable=SC2086
      clang++ $common -I"$RAYLIB_PREFIX/include" \
        "$ROOT/tools/backend_consumer_sweep.cpp" "$ROOT/src/plugins/files.cpp" \
        "$RAYLIB_PREFIX/lib/libraylib.a" \
        -framework OpenGL -framework CoreFoundation -framework Cocoa \
        -framework IOKit -framework CoreGraphics -framework CoreVideo \
        -framework QuartzCore -framework CoreAudio -lobjc \
        -o "$OUT/sweep_RAYLIB"
      ;;
    SOKOL)
      # shellcheck disable=SC2086
      clang++ $common -x objective-c++ \
        "$ROOT/tools/backend_consumer_sweep.cpp" "$ROOT/src/plugins/files.cpp" \
        "$ROOT/examples/web/sokol_impl.cc" \
        -framework Metal -framework MetalKit -framework Cocoa \
        -framework QuartzCore -framework AudioToolbox -framework Foundation \
        -o "$OUT/sweep_SOKOL"
      ;;
    *) echo "unknown backend $backend" >&2; exit 2 ;;
  esac
  "$OUT/sweep_$backend"
done

#!/bin/sh
# Build, link and run tools/backend_consumer_sweep.cpp per backend (macOS).
# Usage: sh tools/backend_consumer_sweep.sh [NONE|RAYLIB|SOKOL ...]
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${SWEEP_OUT:-$(mktemp -d)}
mkdir -p "$OUT/include"
ln -sfn "$ROOT" "$OUT/include/afterhours"
BREW_PREFIX=${BREW_PREFIX:-$(brew --prefix)}
RAYLIB_PREFIX=${RAYLIB_PREFIX:-$(brew --prefix raylib)}
for backend in ${*:-NONE RAYLIB SOKOL}; do
  echo "== backend consumer sweep: $backend"
  flags=""
  libs=""
  case $backend in
    NONE) ;;
    RAYLIB)
      flags="-I$RAYLIB_PREFIX/include"
      libs="$RAYLIB_PREFIX/lib/libraylib.a -framework OpenGL -framework CoreFoundation -framework Cocoa -framework IOKit -framework CoreGraphics -framework CoreVideo -framework QuartzCore -framework CoreAudio -lobjc"
      ;;
    SOKOL)
      flags="-x objective-c++"
      libs="$ROOT/examples/web/sokol_impl.cc -framework Metal -framework MetalKit -framework Cocoa -framework QuartzCore -framework AudioToolbox -framework Foundation"
      ;;
    *) echo "unknown backend $backend" >&2; exit 2 ;;
  esac
  # shellcheck disable=SC2086
  clang++ -std=c++20 -Wall -Wextra -DAFTER_HOURS_USE_$backend \
    -isystem "$OUT/include" -isystem "$ROOT/vendor" \
    -isystem "$BREW_PREFIX/include" $flags \
    "$ROOT/tools/backend_consumer_sweep.cpp" "$ROOT/src/plugins/files.cpp" \
    $libs -o "$OUT/sweep_$backend"
  "$OUT/sweep_$backend"
done

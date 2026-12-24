#!/bin/bash
# Build and run backend_sweep.txt's examples on none, raylib and sokol.
#
# Each leaf makefile picks one backend, so a library change that breaks
# the other two shows up in a game instead of here. This sweep ignores
# the leaf and compiles the same main.cpp three ways, linking and running
# it each time, because compile-only would miss the dangling-symbol class
# of break that started this work. macOS for now: sokol is Metal here, and
# Linux and Windows have their own Vulkan jobs over the test list.
#
#   JOBS=N   parallel builds (default 2)
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/output/backend-sweep"
JOBS="${JOBS:-2}"
mkdir -p "$OUT" "$OUT/logs"

# brew --prefix raylib can name a directory that isn't there on a machine
# where raylib landed in the main prefix, so believe the header instead.
RAYLIB_PREFIX="${RAYLIB_PREFIX:-$(brew --prefix raylib 2>/dev/null)}"
[ -f "$RAYLIB_PREFIX/include/raylib.h" ] || RAYLIB_PREFIX=/opt/homebrew
BREW_PREFIX="${BREW_PREFIX:-$(brew --prefix 2>/dev/null)}"
[ -d "$BREW_PREFIX/include" ] || BREW_PREFIX=/opt/homebrew

INC="$OUT/.afh-include"
mkdir -p "$INC" && ln -sfn "$ROOT" "$INC/afterhours"
COMMON=(-std=c++20 -Wall -Wextra -DFMT_HEADER_ONLY -isystem "$INC"
        -isystem "$ROOT/vendor" -isystem "$BREW_PREFIX/include")

# Sokol's implementation costs more than any example here, so build it once.
if [ ! -f "$OUT/sokol_impl.o" ]; then
  clang++ "${COMMON[@]}" -DAFTER_HOURS_USE_SOKOL -x objective-c++ \
    -c "$ROOT/examples/web/sokol_impl.cc" -o "$OUT/sokol_impl.o" || exit 1
fi

one() {
  local example="$1" backend="$2"
  local name="$(printf '%s' "$example" | tr / __)-$backend"
  local bin="$OUT/$name" log="$OUT/logs/$name.log"
  local flags=("${COMMON[@]}" "-DAFTER_HOURS_USE_$backend")
  local link=()
  case "$backend" in
    RAYLIB) flags+=(-I"$RAYLIB_PREFIX/include")
            link=("$RAYLIB_PREFIX/lib/libraylib.a" -framework OpenGL
                  -framework CoreFoundation -framework Cocoa -framework IOKit
                  -framework CoreGraphics -framework CoreVideo
                  -framework QuartzCore -framework CoreAudio -lobjc) ;;
    SOKOL)  flags+=(-x objective-c++)
            link=("$OUT/sokol_impl.o" -framework Metal -framework MetalKit
                  -framework Cocoa -framework QuartzCore
                  -framework AudioToolbox -framework Foundation) ;;
  esac
  # -x none, or clang reads the sokol object as Objective-C++ source.
  if clang++ "${flags[@]}" "$ROOT/examples/$example/main.cpp" -x none \
       "${link[@]+"${link[@]}"}" -o "$bin" >"$log" 2>&1 &&
     "$bin" >>"$log" 2>&1; then
    echo "ok   $example $backend"
  else
    echo "FAIL $example $backend (see $log)"
    grep -m10 "error:" "$log" || tail -10 "$log"
    return 1
  fi
}
export ROOT OUT RAYLIB_PREFIX
export -f one
# Arrays don't cross into the xargs subshell, so pass the flags as text.
COMMON_TEXT="${COMMON[*]}"
export COMMON_TEXT

# Rebuild COMMON inside each worker from the exported text.
worker() {
  # shellcheck disable=SC2206
  COMMON=($COMMON_TEXT)
  one "$1" "$2"
}
export -f worker

grep -v '^#' "$ROOT/examples/backend_sweep.txt" | grep -v '^$' |
  while read -r e; do for b in NONE RAYLIB SOKOL; do echo "$e $b"; done; done |
  xargs -P "$JOBS" -n 2 bash -c 'worker "$@"' _

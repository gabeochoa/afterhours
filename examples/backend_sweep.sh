#!/bin/bash
# Build, link and run backend_sweep.txt on none, raylib and sokol (macOS).
# JOBS=N sets parallelism (default 2).
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="$ROOT/output/backend-sweep"
JOBS="${JOBS:-2}"
mkdir -p "$OUT" "$OUT/logs"

# brew --prefix can name a missing directory; believe the header.
RAYLIB_PREFIX="${RAYLIB_PREFIX:-$(brew --prefix raylib 2>/dev/null)}"
[ -f "$RAYLIB_PREFIX/include/raylib.h" ] || RAYLIB_PREFIX=/opt/homebrew
BREW_PREFIX="${BREW_PREFIX:-$(brew --prefix 2>/dev/null)}"
[ -d "$BREW_PREFIX/include" ] || BREW_PREFIX=/opt/homebrew

INC="$OUT/.afh-include"
mkdir -p "$INC" && ln -sfn "$ROOT" "$INC/afterhours"
COMMON=(-std=c++20 -Wall -Wextra -DFMT_HEADER_ONLY -isystem "$INC"
        -isystem "$ROOT/vendor" -isystem "$BREW_PREFIX/include")

if [ ! -f "$OUT/sokol_impl.o" ]; then
  clang++ "${COMMON[@]}" -DAFTER_HOURS_USE_SOKOL -x objective-c++ \
    -c "$ROOT/examples/web/sokol_impl.cc" -o "$OUT/sokol_impl.o" || exit 1
fi

one() {
  COMMON=($COMMON_TEXT) # arrays do not cross into xargs subshells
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
COMMON_TEXT="${COMMON[*]}"
export ROOT OUT RAYLIB_PREFIX COMMON_TEXT
export -f one

grep -Ev '^(#|$)' "$ROOT/examples/backend_sweep.txt" |
  while read -r e; do for b in NONE RAYLIB SOKOL; do echo "$e $b"; done; done |
  xargs -P "$JOBS" -n 2 bash -c 'one "$@"' _

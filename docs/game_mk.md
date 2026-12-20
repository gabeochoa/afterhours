# Building a game with tools/game.mk

A game's Makefile should hold the game's own facts and nothing else. The
warning block, the library translation units, the backend's frameworks and
the packaging all live in `tools/game.mk`, so a new game doesn't start by
copying an old game's Makefile and keeping its name, its stale Windows paths
and its missing yyjson.

```make
APP_NAME := my_game
APP_ID := com.example.my_game
APP_VERSION := 0.2.0
BACKEND := sokol

include vendor/afterhours/tools/game.mk
```

`APP_NAME` is required, and the include refuses to parse without it. Sources
default to `src/*.cpp`; set `SOURCES` when a game has more than that. The
header of `tools/game.mk` lists every other input.

## What you get

- `make` builds the desktop binary into `output/` and copies `resources/`
  beside it. `files.cpp`, `settings.cpp` and `yyjson.c` (as C) are in the
  build by default, because settings without yyjson is a link error that the
  old template shipped. Set `PLUGINS` to change that, or to nothing at all.
- `make windows` cross-compiles from macOS with `zig c++`. Sokol becomes
  Vulkan there and needs no vendored library. Raylib needs one, so the build
  asks for `RAYLIB_WINDOWS_DIR` instead of guessing a path on somebody's F:
  drive.
- `make package` makes a `.app` through `tools/mk_bundle.sh`, and
  `make package-windows` makes a versioned zip holding the `.exe`, its DLLs
  and `resources/`.
- The binary knows who it is: `AFTERHOURS_APP_NAME`, `AFTERHOURS_APP_VERSION`
  and `AFTERHOURS_BUILD_ID` (short commit, plus `-dirty`) are defined for
  every translation unit, and objects depend on a stamp file so a new commit
  can't leave the old build id in a binary that never recompiled.
- `COVERAGE=1` keeps its own object tree and uses the system compiler, since
  zig ships no LLVM profile runtime. Web is `tools/web.mk`.

## What it doesn't do

It doesn't build a precompiled header or a compiled core. `EXTRA_CXXFLAGS`,
`EXTRA_OBJECT_DEPS` and the `AH_GAME_CXXFLAGS` / `AH_GAME_INCLUDES` /
`AH_GAME_OBJECTS` variables it leaves behind are the seam for that work: a
PCH built with these flags composes by adding `-include-pch` and a
prerequisite, rather than by this file growing a second opinion about it.

Steam packaging, capture grids and marketing cuts aren't here either. They
belong beside a real release, which is when app ids and signing get tested.

`examples/game_mk` is a whole game built this way, headless so it can run
anywhere, and `tests/game_mk_test.cpp` checks what make would run for each
backend and target without needing zig.

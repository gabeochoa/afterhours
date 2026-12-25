# Build speed

Including the UI is most of a game file's compile: on an M1 Pro, 4.3s of a
typical screen's 5.8s at `-O0 -g`. It is afterhours' header bodies and the
template instantiations they drag into every translation unit, not the
standard library, raylib, or the linker.

## The PCH

```sh
PCH=$(python3 vendor/afterhours/tools/ah_pch.py build \
    --out build/pch --backend raylib -- \
    -std=c++20 -O0 -g '-DFMT_HEADER_ONLY=' \
    -isystem vendor/afterhours/vendor -isystem "$BREW/include" \
    -I"$RAYLIB/include")
clang++ -std=c++20 -O0 -g '-DFMT_HEADER_ONLY=' -DAFTER_HOURS_USE_RAYLIB= \
    ... -include-pch "$PCH" -c src/hud.cpp -o build/hud.o
```

Pass the flags the game files are compiled with; output/depfile flags are
dropped, source files and an existing `-include-pch` refused. `path` prints
the name without building, for a makefile that needs the target first.

Profiles are `ui` (default), `graphics` and `ecs`. The UI profile also
instantiates `ui::setup_with_resolution<>` and both `DefaultAction` render
bridges; a custom action enum still gets the parse. `--include-before` puts
a config header in front, `--include-after` adds a harness or plugin.
Backends are `raylib`, `sokol`, `none` and `psx`, with `--language
objective-c++` for sokol on macOS; none/psx get no `graphics.h`.

One PCH per configuration: the name hashes checkout, profile, backend,
language, compiler and version, SDK, every flag and the generated header.
The build is locked and atomic, with a depfile; re-running is a no-op while
headers are unchanged. Expect 100-115 MB per UI configuration.

Busy machine, Apple clang 17, `-O0 -g`, interleaved n=5; read the paired delta:

| Translation unit | CPU median, no PCH | with PCH | paired delta |
|---|---:|---:|---:|
| 89-line game screen | 8.83s | 4.41s | -4.42s |
| README hello | 11.65s | 7.04s | -4.60s |

A PCH removes parsing and instantiation, not per-file code generation.

## Limits

Clang only (Apple, upstream, `zig c++`); GCC/MSVC are refused, and
Emscripten is not exercised yet.

Configuration must be on the command line. A source `#define` the PCH has
already parsed past would silently compile the PCH's meaning, so check:

```sh
python3 vendor/afterhours/tools/ah_pch.py check src/*.cpp -- \
    '-DFMT_HEADER_ONLY=' -DAFTER_HOURS_USE_RAYLIB=
```

It follows quoted includes outside `src/` and `vendor/`, proves the dead
defaults the tree uses, and fails safe on anything else. Replaced logging
and implementation macros never pass from the source; put them in a config
header given to `--include-before`, or leave the file out.

Editing a UI header rebuilds the PCH and everything downstream, and an
oversized profile costs headers and possibly symbols. Match profile to file.

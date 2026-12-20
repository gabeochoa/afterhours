# Build speed

Including the UI is most of a game file's compile. On an M1 Pro a typical
89-line screen (four components, movement and combat, a HUD and a settings
screen) took 5.8s of CPU at `-O0 -g`, and including the UI and writing
nothing took 4.3s. That is not the standard library, raylib, or the linker:
every stdlib header the hello example uses parses in 0.56s, `raylib.h` in
0.024s, and hello links in 0.16s. It is afterhours' own header bodies plus
the template instantiations they drag into every translation unit.

A generated precompiled header is the step available today. The structural
step, an optional compiled core, is later work and does not change anything
here: whatever stays in headers still wants a PCH.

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

Pass the flags the game files are compiled with. Output and depfile flags
are dropped, so a makefile can hand over its one flag list; source files and
an existing `-include-pch` are refused. The script generates the header,
compiles it with `-fpch-instantiate-templates` and
`-Xclang -fno-pch-timestamp`, and prints the path. `path` prints the same
name without building, for a makefile that needs the target first.

Profiles are `ui` (the default), `graphics` and `ecs`. The UI profile also
instantiates `ui::setup_with_resolution<>` and both `DefaultAction` render
bridges, because parsing the UI is only half of it: `main()` and most
screens would otherwise instantiate the same setup and rendering systems
again in every file. A game with its own action enum still gets the parse
and instantiates its own enum as before. `--include-before` puts a game
config header in front of afterhours and `--include-after` adds a harness
or a plugin the whole game includes.

Backends are `raylib`, `sokol`, `none` and `psx`, with `--language
objective-c++` for sokol on macOS. None and psx get no `graphics.h`, because
that header #errors without a graphics API; their UI is the UI without it.

One PCH per configuration, and the file name says which. It hashes the
checkout, profile, backend, language, compiler and its version, SDK, every
flag and the generated header, so a different `AFTER_HOURS_MAX_COMPONENTS`,
`-gmodules`, C++23, a new compiler or a second clone is a different file
rather than a stale one clang may or may not reject. The build takes a file
lock and renames the result into place, so parallel makes sharing an output
directory get one PCH, and a depfile beside it lists the headers it came
from. Re-running the command is a no-op while those headers are unchanged.

Expect about 100 to 115 MB and a few seconds per UI configuration on disk.
That is the trade: one configuration is cheap, a matrix of them is a
gigabyte nobody should keep.

## What it measured

Same machine, same flags, Apple clang 17, `-std=c++20 -O0 -g`, raylib,
interleaved rounds, CPU time from `wait4` rusage, n=5. The machine was
busy with other work throughout (load 75 to 125 on 10 cores), so the
absolute seconds are well above a quiet machine's and the paired delta
inside each round is the number to read. A quieter audit of the same two
files at catalog flags measured the screen at 5.64s without and 2.71s with
a warmed, template-instantiated PCH, and UI tests about 3.1s faster each.

| Translation unit | CPU median, no PCH | with PCH | paired delta |
|---|---:|---:|---:|
| 89-line game screen | 8.83s | 4.41s | -4.42s |
| README hello | 11.65s | 7.04s | -4.60s |

Object size barely moves (10.43 MB to 10.43 MB for the screen). A PCH
removes parsing and instantiation, not the library code generation and
debug info still emitted per file, which is what remains and why this is
half the answer rather than all of it.

## Limits, stated plainly

Clang only. Apple clang, upstream clang and `zig c++` work. GCC
precompiled headers and MSVC `/Yc` are different mechanisms with different
rules about what may precede them, so the script refuses a compiler that is
not a clang instead of pretending one recipe covers them. Emscripten is
clang too, and the web section below is it exercised.

Configuration must be on the command line. A PCH has already parsed the
headers, so a source file that writes `#define AFTER_HOURS_USE_NONE`,
`AFTER_HOURS_REPLACE_LOGGING`, a host `RectangleType`, or
`AFTERHOURS_STB_IMAGE_IMPLEMENTATION` before its includes would compile the
PCH's meaning and say nothing. That is the one silent failure in this whole
arrangement, so it is checked rather than documented and hoped for:

```sh
python3 vendor/afterhours/tools/ah_pch.py check src/*.cpp -- \
    '-DFMT_HEADER_ONLY=' -DAFTER_HOURS_USE_RAYLIB=
```

It follows quoted includes outside `src/` and `vendor/`, because a harness
header or a wrapper that includes another `.cpp` is where defines live. It
knows the defaults the tree actually uses (a harness picking the none
backend only when nobody picked anything is a dead branch once the command
line has picked), and anything it cannot prove fails safe: no PCH for that
file. Replaced logging and implementation macros never pass from the
source, because the first needs the host `log_*` macros visible inside the
library headers and the second would turn one file's definitions into every
file's. Put those in a config header given to `--include-before`, or leave
the file out.

Two more costs worth knowing. Editing an afterhours UI header rebuilds the
PCH and then every file that includes it, so a PCH is a large win for game
edits and a cliff for library edits; the depfile at least makes that
correct rather than stale. And a file given a profile larger than it uses
pays for headers it never asked for, and may acquire symbols it never
linked, so match the profile to the file: ECS files get `ecs`, screens get
`ui`, and a file that includes neither gets nothing.

## Not re-deriving it per game

`tools/afterhours.mk` and `tools/afterhours.zig` own the PCH, objects,
dependencies, debug level, cache and the implementation objects. Games were
each re-deriving that in Make, Zig and web scripts, with different flags and
the same stale-dependency bugs: `-MMD` beside `-isystem`, which tracks no
afterhours header at all, a PCH that every object depends on with no
eligibility check, ccache turned on without the settings that let it cache
a PCH translation unit, and `sokol_impl.cc` and `files.cpp` recompiled per
binary.

```make
AH_BACKEND := raylib
AH_SRCS := src/main.cpp src/hud.cpp
AH_ECS_SRCS := src/sim.cpp
AH_NO_PCH_SRCS := src/stb_impl.cpp
AH_IMPL := files settings yyjson
AH_DEBUG := modules
AH_CACHE := ccache
include vendor/afterhours/tools/afterhours.mk

game: $(AH_OBJECTS)
	$(CXX) $^ $(LDFLAGS) -o $@
```

```zig
const ah = @import("vendor/afterhours/tools/afterhours.zig");
ah.add(b, exe, .{
    .root = "vendor/afterhours",
    .backend = .raylib,
    .ui_sources = &.{ "src/main.cpp", "src/hud.cpp" },
    .ecs_sources = &.{"src/sim.cpp"},
    .impl = .{ .files = true, .settings = true, .yyjson = true },
    .debug = .modules,
});
```

Sources are listed by the profile they should get, because that is the one
thing the glue cannot infer honestly from a file name. Implementation
objects (`files`, `settings`, `yyjson`, `file_watcher`, `sokol`) compile
once in the game's configuration and never with a PCH: they define the
sentinels that say they were compiled, or `SOKOL_IMPL`. The canonical sokol
translation unit is the web example's, so there is still one copy.

This is compile-speed glue and nothing else. It does not package, sign,
bundle, zip for itch, stamp a version or build for the web, and linking
frameworks and raylib stays the game's. Shared build, release and Sokol
scaffolding is the gaps list's first item, with different donor projects
and a release to test it against; putting the two in one file is how ten
projects ended up sharing a Makefile family nobody could change in one
place. If that work lands a `tools/game.mk`, it should include this one.

Under Zig the cache is Zig's own content cache, so there is no ccache to
configure. The PCH is the awkward part: `std.Build` has no PCH concept, no
way to name a generated file in a C source's flags, and does not show the
clang arguments it adds itself. So a Run step builds it with `zig c++` at a
path the helper chooses and the sources name it. That is tested native on
macOS with Zig 0.16. A cross build passes the module's triple, and if Zig's
own arguments ever disagree with the PCH clang refuses it rather than
compiling something else; `pch = false` is the escape hatch. Native Apple
clang is still faster per file than `zig c++`, which is a reason to cross
with Zig and iterate with Make where a game has both.

## This repo

Tests, the catalog and the top-level examples build as objects now. A test
is one object and a link; `sokol_impl.o`, `yyjson.o`, `settings`, the file
watcher and the native dialogs are shared, and `files.cpp` is three objects
rather than one, because plain tests compile it with no backend define,
raylib tests with raylib and sokol tests as Objective-C++ with sokol.
Picking one of those for everybody would be the mixed-configuration problem
this is supposed to remove. Windows/Vulkan cross-builds get objects, a
shared sokol implementation and depfiles, and no PCH: a cross PCH through
`zig c++` is not exercised and sixteen files is not the edit loop.

The flags stay in the makefiles. `tools/ah_compile.py` reads the compile it
was handed and decides whether a PCH is honest for it, because a second copy
of that matrix in a script is a second place to be wrong: plain test flags
alone hide the none backend (the harness defaults it), sokol (the source
says so) and raylib (`src/config.h` defaults it). `AH_PCH=0` turns the PCH
off and changes nothing else, `AH_PCH_VERBOSE=1` says what each file got,
and `--explain` prints the decision without compiling.

Counted from `make -n` over the whole tree, not estimated:

| | compiles | with a PCH | PCH configurations |
|---|---:|---:|---:|
| tests, 472 binaries | 484 | 312 | 16 |
| catalog, 154 leaves | 164 | 118 | 13 |

The big ones are the ones that matter: 107 none-harness tests share one UI
PCH, 50 raylib-harness another, 40 raylib graphics, 29 sokol graphics. The
rest of the sixteen are E2E, ECS and a few small groups, and three ECS
singletons (`AFTER_HOURS_DEBUG`, `AFTER_HOURS_ENABLE_RANDOM` and an
unguarded `#define AFTER_HOURS_USE_NONE 1`) that cost a 30 MB PCH each and
are worth folding into the makefiles someday. What stays plain is mostly
files that include no profile the wrapper can prove, plus the ones that must:
replaced logging, STB and fontstash implementations, single-collection,
profiling, the pedantic `-Werror` test, the web simulation and the optimised
benchmarks.

Two costs to expect. A clean build writes roughly a gigabyte of PCHs for
the configurations it touches, and the first file of a configuration waits
for its PCH while other files of that configuration wait on the lock.
Parallelism across configurations is unaffected, and every build after that
is the point. Editing a UI header still rebuilds the UI PCHs and everything
downstream of them, which no arrangement of flags fixes.

## The web

`tools/web.mk` had objects and none of the rest. No depfiles, so a header
edit rebuilt nothing and the browser ran the old game; no PCH and no cache;
and a phony link behind a staging step that deleted and recopied the
resources, so every make paid Asyncify again for no edit at all. The sokol
example was one invocation for both files, so editing `main.cpp` recompiled
sokol, fontstash, stb and dr_mp3 too. Downstream it was worse in the usual
ways: `-MMD` beside `-isystem`, and one `em++` for every source.

Both have objects with `-MD` depfiles, a per-configuration PCH through
`ah_compile.py`, file targets for the shell, the staged resources and the
link, and `WEB_CACHE=ccache`. The wrapper reads each compile, so `files.cpp`,
an STB implementation and replaced logging stay plain without a game listing
its sources twice, and C sources such as yyjson compile as C with
dependencies. `--allow-optimised` is new and is the point: an `-O2` benchmark
singleton is not worth a PCH, and an `-O2` game is exactly the clean build
one is for. ccache wraps the clang inside `em++` through
`EM_COMPILER_WRAPPER`, with the sloppiness that lets it cache a PCH
translation unit at all. Objects and PCHs live beside the output directory,
not in it, because `make web` zips the output and a 100 MB PCH is not a game.

Profiles are directories, so switching never reads the other one's objects.
Release keeps `output/web` and the flags a game already states. Dev is `-O1`
with line tables and `NDEBUG` off in `output/web-dev`, and its flags come
after `WEB_CXXFLAGS` because the last `-O` wins and a game that copied the
old `-O2` list years ago should still get a dev build. That found a real bug:
`ah_compile.py` sorted defines to the end of the PCH flags, which put
`-DNDEBUG` after dev's `-UNDEBUG` and built a PCH clang refused to use with
the original flags. Undefines are applied in order now.

Asyncify is a property of the loop, not the profile. It dominates the link
and a blocking `while (!WindowShouldClose())` cannot run without it, so
"only in release where possible" means a callback game pays for it in neither
profile and a blocking game keeps it in both, at `-O1` in dev.
`WEB_LOOP=callback` says which game this is and `WEB_ASYNCIFY=0` says the game
knows better. Sokol drives requestAnimationFrame, so the example has no
Asyncify at all.

`tools/fixtures/web-game` is a raylib consumer with four UI files, JSON in C,
`files.cpp` and a resource. On Boulder with Emscripten 7.0.3 and raylib 5.5,
at `-j2` with other work running throughout (load 44 to 78 on 10 cores), one
clean round each: release with a PCH was 32.4s wall and 53.2 CPU-seconds
against 39.3 and 63.9 without, dev was 24.5s, and a second make was 0.6s and
did nothing. The link alone, same dev objects, was 6.0 and 5.4s with
Asyncify against 1.0 and 0.8 without, for a 16.7 MB wasm against 11.7. A
header edit rebuilt the five C++ files that include it and the link, not
`files.cpp` or yyjson. With ccache, deleting the output and rebuilding hit
9 of 9 calls, both PCHs included, and took 7.7s against 30.9 cold, most of
what remains being the Asyncify link no object cache can help. The sokol
example built dev in 6.7s and release in 6.9s. None of that is a browser:
the wasm validates, and audio, fullscreen and the shell still want a person
with a tab open.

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
clang and is not exercised here yet.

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

## Shards and affected tests

```sh
make -C tests test-shards
make -C tests test-shard SHARD=none-ui-1 JOBS=8
make -C tests test-deps                 # bootstrap the .d graph, once
make -C tests test-affected BASE=HEAD   # working tree included
make -C tests affected BASE=origin/main # just the list
```

`tests/Makefile` stays the only test matrix. `tools/ah_tests.py` reads
`make -n -B all` and the decision `ah_compile.py` makes for each real
compile, because plain flags alone hide the none harness, an in-source
sokol backend and `src/config.h` defaulting to raylib. That gives twelve
shards on macOS: none UI in three, raylib UI in two, raylib graphics,
raylib ECS, raylib plain, none ECS, none plain, sokol, and the twenty
outliers with configurations of their own (single collection, profiling,
replaced logging, STB implementations, the web simulation, the pedantic
`-Werror` test, PSX, macOS gestures). A group splits round robin over sorted
names when a rough profile weight says it would dominate the others, so
`capture_*` and `e2e_*` do not all land in one job. The weights are the
audit's stratified compile seconds, not timings of these tests, and the
small shards are configuration purity rather than balance: `none-ecs` is 17
tests against 41 in a none-UI shard. `ah_tests.py shards --json` is there
for a CI matrix.

A shard is not a linked-together binary, deliberately. The tests have 24
top-level type names in more than one file, 17 copies of `TestEntry`, five
tests that double raylib's input functions and must not link the real
archive, backend variants of one source, crash tests, and a Metal backend
that cannot be re-initialised. Renaming 472 mains solves the first symbol
and none of the rest, and every global constructor would run before a fork
could isolate anything. So the runner keeps one process per test, starts
expensive and serial work first, never overlaps two sokol tests, never
overlaps variants that share a local `.cpp` and the fixed scratch paths in
it, and gives each test a private `TMPDIR`. A failure prints that test's
output and the rest still run, a timeout kills the process group, and a
missing binary is an error rather than the skip a shell glob used to make
it. What this does not save is the 472 links. They measured about 0.05 to
0.16s each in the audit, and links were never the edit loop.

Affected selection is the per-object `.d` graph, shared implementation
objects and the web-metal probes included, plus the data defines that name
fixture and model paths. Counted on the real graph (484 depfiles, 472
tests), not estimated:

| changed | tests | compile weight |
|---|---:|---:|
| `src/plugins/ui/text_input/text_area.h` | 11 | 3.6% |
| `src/backends/sokol/drawing_helpers.h` | 34 | 6.2% |
| `src/plugins/files.cpp` | 34 | 5.1% |
| `src/backends/raylib/drawing_helpers.h` | 108 | 27.2% |
| `tests/ui_test_harness.h` | 194 | 64.0% |
| `src/plugins/ui/rendering.h` | 206 | 66.8% |
| `src/logging.h` | 443 | 96.8% |
| a doc, or a catalog example no test includes | 0 | 0% |

The weight is the same rough profile ratio the shards use. There is no
small core-header edit, and selection says so instead of hiding it.

Everything it cannot prove runs everything. A missing, empty or unreadable
depfile, `tests/Makefile` or the compile tools, a runtime asset under
`src/assets/` or `resources/` that no depfile mentions, and code under
`src/`, `tests/` or `vendor/` that no depfile mentions all fall back to the
whole suite, with the reason on stderr. That last one is the new-header
case: a stale graph cannot place a file that did not exist when it was
written, and `__has_include` means an unchanged header can start including
it. `make test-deps` refreshes the graph with the preprocessor over the
makefile's own commands when somebody asks; selection never does it behind
their back, and a real compile overwrites each depfile anyway. The graph is
still the pre-edit graph in one respect that matters and is safe: editing a
header to include a new one selects everything that included the edited
header, plus everything again if the new header is in the same change.
Boundary scripts select no binaries, so `test-affected` runs
`check-boundaries` first and always.

Two costs. Reading the manifest and 484 depfiles is seconds, not
milliseconds, and most of a depfile is the SDK. And shards run in separate
CI jobs would each rebuild their configuration's PCH; that is what the
cache is for, and no workflow changes here.

## Unity, for clean builds only

```make
AH_UNITY := ci        # or release; there is no development spelling
AH_UNITY_SIZE := 8
AH_UNITY_EXCLUDE := src/weird.cpp
include vendor/afterhours/tools/afterhours.mk
```

```zig
.unity = .ci,
.unity_size = 8,
.unity_exclude = &.{"src/weird.cpp"},
```

Five similar screens measured 33.0 CPU-seconds serially and 6.7 in one
group in the audit, and touching one of them then rebuilt 6.7 seconds
instead of 5.8. That is the whole design: a clean-build win with an
edit-loop loss, so the knob names the build that may have it. `AH_UNITY=1`,
`dev` and `true` are errors that say why, and the Zig type has no development
case at all. Development stays one object per file, with the PCH.

Groups are per profile, contiguous in the order the game listed, and
generated by `tools/ah_unity.py` while the glue is still working out its
object lists. Contiguous is less clever than balancing by bytes and more
useful: related screens stay together, and a game that reorders or excludes
a file knows exactly what moved. Plain sources and implementation objects
never join a group, because they are plain for reasons a neighbour must not
see, and unity is precisely neighbours seeing each other. An excluded source
keeps its own object and its profile's PCH. The generated file includes its
members by absolute path, so the depfile lists them all, an edit rebuilds
only its group, and `ah_pch.py check` follows the same includes before a PCH
is allowed.

The cost is the one unity always has. Statics, anonymous namespaces, macros
and using-directives in one member are visible to the next, so two screens
with a static `check` will not compile together until one is renamed,
namespaced or excluded, and a macro one file defines can quietly change the
next. A group also puts several UI files' code generation in one compiler
process, which at `-O2` is memory a small CI runner may not have; that is
what the size is for. Test unity is not offered at all, for the reasons in
the shards section: 472 mains, shared type names and raylib doubles.

`tools/fixtures/unity-game` is a game-shaped consumer CI builds three ways:
seven UI files, two ECS files, one plain file and the files object, loose, in
CI groups and in release groups at `-O2`, with the programs' output compared.
On Boulder, two clean rounds at `-j2`, `-O0 -g`, group size 4, with other
work running throughout (load 66 to 116 on 10 cores), loose was 33.5 and
36.4 CPU-seconds with a PCH against unity's 20.4 and 18.5, and 57.1 and 48.8
without a PCH against 22.7 and 17.4. Eleven compiles became five. A fixture
this small also shows the other edge: unity without a PCH was faster than
unity with one, because two PCHs are a fixed cost seven UI files in two
groups do not earn back. A game with a hundred screens is not this fixture,
and neither number should be read as its promise.

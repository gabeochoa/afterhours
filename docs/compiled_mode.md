# Compiled mode

Header-only by default. Compiled mode builds non-template bodies once into
a static library inside the game, with its config; no shipped binary can
exist (backend, limits, host types, compiler all change the bodies).

## One config file

A game keeps its choices in `afterhours_config.h` and names it on every
command line that compiles afterhours:

```sh
-DAFTER_HOURS_USER_CONFIG='"afterhours_config.h"' -I.
```

`src/config.h` includes it before it does anything else, and `logging.h`,
`developer.h` and the core headers include `config.h` first, so the file
can do the three things a command line cannot: declare host types, replace
the logger, and be seen by a library translation unit that has no idea
what `main.cpp` defined at the top. In-source defines are the norm in
existing games and they are exactly what a compiled unit cannot see.

Start from `tools/afterhours_config.example.h`. The rules are in it: no
afterhours includes, include what you use, one home per choice. Without
the flag nothing looks for the file, so header-only games that keep their
choices in `-D` flags are unchanged. A user config is worth having in
header-only mode too, for the same one-home reason, but it is not required
there.

## The switch

`AH_COMPILED` means the bodies are in the archive. It is a presence toggle
like every other afterhours toggle, so `AH_COMPILED=0` still means
compiled; drop the define to turn it off. `AFTER_HOURS_COMPILED` is the
same switch under the long name, and `config.h` defines whichever one was
missing.

`AH_DEF` marks a moved definition:

| | `AH_DEF` | who includes `foo_impl.h` |
|---|---|---|
| header-only | `inline` | `foo.h`, at the bottom |
| compiled | nothing | one library unit |

That is the whole mechanism. There is no implementation macro to define in
one game file, no export macro, and no shared library: component ids are
assigned by first use through function-local statics, so two copies of the
ECS in one process would assign different ids. One static archive per
config, linked into one executable.

## The library and the glue

`tools/afterhours_lib_sources.txt`: one `<group> <source>` per line, read by
Make, embedded by Zig. No condition column; units self-guard. `.c` gets C
flags, `.mm` is skipped off Apple. Groups follow dependencies; `core` is
not optional, and no groups means every group (say `core` if that is all
you want).

```make
AH_CONFIG       := afterhours_config.h
AH_BUILD_DIR    := build/afterhours
AH_COMMON_FLAGS := -Ivendor -isystem vendor/afterhours/vendor \
                   -I$(RAYLIB_INCLUDE) -DFMT_HEADER_ONLY
all: game
include vendor/afterhours/tools/afterhours_lib.mk

game.o: game.cpp
	$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) \
	    -O0 -g -MD -MP -c $< -o $@
game: game.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)
	$(CXX) $^ -o $@
```

Zig: one `Options` to `addLibrary` and `configureGame`. Library objects get
`-O2 -gline-tables-only`; the game's mode only keeps defines agreeing.

Library half only. PCH/cache/debug/game objects are `tools/afterhours.mk`
and `.zig`: put `-DAH_COMPILED=1` and the config in that glue's defines,
include it first, and the library adopts its flags and compiler.

### What is in it today

| Unit | Bodies | Stayed inline |
|---|---|---|
| `color` | HSV, hex strings, luminance, contrast, WCAG, auto text colour, contrast search, font weight | `constexpr` constructors and channel arithmetic: darken, lighten, lerp, opacity, mix, brightness |
| `compression` | stored-block compressor, the whole inflater and its `BitReader` and `Huffman` types | nothing |
| `hash` | the `core_hash` loop | the two constants |
| `local_time` | `to_local_time`, `local_time_now`, and `<ctime>` with them | weekday and month names |

All `core` (drawing calls colour). `examples/catalog/utility/compiled_hello`
builds hello both ways and times clean vs touched.

## The fingerprint

An archive says nothing about the config it was built with, so
`src/lib/config_fingerprint.cpp` defines one sentinel whose type encodes
it, and every compiled unit that includes `developer.h` references the
sentinel for its own config. A mismatch is one undefined symbol at link
time with every axis labelled:

```
afterhours::detail::AFTERHOURS_config_fingerprint__link_libafterhours_built_with_exactly_this_config(
    afterhours::detail::config_fingerprint<
        afterhours::detail::compiled_abi_version<1ll>,
        afterhours::detail::backend<8ll>,
        afterhours::detail::max_components<192ll>, ...>*)
```

That is the config your unit wanted. The archive's side is the same symbol
in the archive:

```sh
nm -C libafterhours.a | grep config_fingerprint   # c++filt on ELF
```

Axes are the labelled structs in `src/config_fingerprint.h`.

Per unit: one stray define fails by itself. `src/lib/config_check.cpp`
(game flags, plain object) covers games with no `developer.h` unit.
Optimisation/debug are not axes; `NDEBUG` is. It sees defines at
`developer.h` include time, and type sizes not header text, so custom
types/loggers set `AFTER_HOURS_CONFIG_ID`.

`AFTER_HOURS_CONFIG_FINGERPRINT_EXEMPT` drops one unit's reference: only
for a slice under another config sharing no layout, never to quiet a
mismatch (`files.cpp` on Windows is fixed by moving files, not exempting).

## Moving a subsystem

`tests/fixtures/compiled_probe/` is the smallest module that follows this,
and it compiles in both modes in the suite. The steps:

1. **Pick bodies, not files.** Non-template, not `constexpr`, and not
   trivial. A one-line accessor that a render loop calls per widget stays
   inline; without LTO a release game would trade an inlined load for a
   call. Templates, concepts, `constexpr` and default arguments stay in
   the header because they have to. Layout does not change to make a move
   easier.
2. **The public header declares.** It includes `config.h` (directly, not
   by luck through another header), keeps its types and inline pieces,
   declares the moved functions plainly, with no `inline`, no `static` and
   no `AH_DEF`, and ends with:

   ```cpp
   #ifndef AH_COMPILED
   #include "foo_impl.h"
   #endif
   ```

   Includes that only the bodies needed move to the impl header. That is
   most of the parse win, and it is the part that is easy to forget.
   The header still has to be self-contained: a declaration naming
   `std::optional` includes `<optional>`.
3. **`foo_impl.h` sits beside `foo.h`** and is the only impl naming in the
   tree: same directory, same stem, `_impl.h`. It has `#pragma once`,
   includes `foo.h` first, and defines everything with `AH_DEF`. One impl
   header per public header, even when a subsystem is several headers, so
   a header-only consumer pays for what it included and nothing else.
4. **One library unit in `src/lib/`**, named for the module, containing
   the impl include and a comment saying what it is. A unit that only
   applies to one backend or feature guards itself with the config macro
   and compiles to nothing elsewhere, rather than the glue learning to
   read a config file it does not own.
5. **List the unit** in `tools/afterhours_lib_sources.txt`, one
   `<group> <source>` line, in the group its dependencies put it in rather
   than the folder it came from. Something the backend calls cannot be in
   a group a backend-only game leaves out. Make and Zig both read that
   file, so there is no second list to update.
6. **Test both modes.** The existing tests for the subsystem in
   header-only, and a compiled program that calls the moved bodies and
   gets the same answer. A move that only compiles is not a move that
   works: the failure it invites is a body nobody linked.

Details that come up every time:

* **Members.** Declare in the class, define out of line with `AH_DEF`,
  special members included. `AH_DEF Foo::~Foo() = default;` works in both
  modes, and in compiled mode it is what gives the class a key function,
  so its vtable is emitted once instead of weakly everywhere.
* **Variables.** `extern int x;` in the header, `AH_DEF int x = 0;` in the
  impl. Inline variables and `inline constexpr` can stay where they are;
  move one only when its initializer is the expensive part.
* **Impl-only helpers and types** go in a named detail namespace of the
  module's own, with `AH_DEF` on the functions. Never an anonymous
  namespace and never `static` in an impl header: in header-only mode those
  are a different entity in every unit that includes the file, and an
  inline function calling one is an ODR violation that usually works.
  Existing `static` free functions in a public header lose the `static`
  when they move, which also makes their address process-wide.
* **Function-local statics** are fine and get better: one in the archive
  instead of one vague-linkage copy the linker folds. A warning that fired
  once per unit through a `static` helper now fires once per process.
  Check that is what the code meant.
* **Attributes** go on the declaration. `[[nodiscard]]` on the definition
  as well is noise.
* **Backend arms** stay in the impl header under the same `#if` they were
  under, unless the arms have different includes or languages. Sokol on
  Apple is Objective-C++ and sokol on Windows is not, so that subsystem
  gets a `.mm` unit and a `.cpp` unit that guards Apple out, both listed.
* **A new config macro** that a compiled body or layout can see gets an
  axis in `src/config_fingerprint.h` in the same change, and a line in
  `AXES` in `tests/config_fingerprint_check.py`. A tunable whose default
  lives in your header fingerprints as that default when unset, because
  your header is included after `developer.h`. Changing a compiled
  declaration or layout in a way no axis can see means bumping
  `AFTER_HOURS_COMPILED_ABI_VERSION`.
* **Explicit instantiation** is not `AH_DEF`. A closed set of template
  instantiations is its own unit with `extern template` declarations, and
  the custom case keeps the header path.

## By hand

The glue above is the supported way in, but nothing here needs it:

```sh
FLAGS="-std=c++20 -DAH_COMPILED=1 -DAFTER_HOURS_USER_CONFIG='\"afterhours_config.h\"' -I. -Ivendor -isystem vendor/afterhours/vendor"
clang++ $FLAGS -O2 -gline-tables-only -c vendor/afterhours/src/lib/config_fingerprint.cpp
# ... one line per library unit, then
ar rcs libafterhours.a *.o
clang++ $FLAGS -O0 -c vendor/afterhours/src/lib/config_check.cpp
clang++ $FLAGS -O0 main.cpp config_check.o libafterhours.a -o game
```

`tests/config_fingerprint_check.py` is the executable version of this
page's claims: both modes, a user config reaching layout and a replaced
logger, a matching archive, and one axis at a time changed on the game
side.

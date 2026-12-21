# Compiled mode

Afterhours is header-only by default and stays that way. Compiled mode is
the opt-in alternative: non-template bodies are built once into a static
library inside the game that uses them, with that game's config, and the
headers only declare them. There is no shipped binary and there cannot be
one. Backend, component limits, host types, a replaced logger, compiler,
standard library and raylib version all change what the bodies are.

This file is the contract for both sides: a game turning it on, and a
subsystem moving its bodies out of its header.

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

`tools/afterhours_lib_sources.txt` is the list of units, one
`<group> <source>` per line. Make reads it and Zig embeds it, so a
subsystem adds one line there rather than teaching two build systems
about itself. There is no condition column: a unit that only applies to
one backend or feature guards itself with the config macro and compiles
to nothing elsewhere, so the glue never has to read a config file it does
not own. Language is the extension. `.c` gets C flags, `.mm` is
Objective-C++ and is skipped where the target is not Apple.

A group is what a game can leave out, so it follows dependencies rather
than folders. `core` is not optional, because the fingerprint is in it.
The other names subsystems are moving into are `ui`, `backend`, `input`,
`files`, `audio` and `e2e`. A game that asks for no groups gets every
group in the list, which means a game that wants only the ECS should say
`core` now rather than discover the UI at the next submodule bump.

Make:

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

Zig is `tools/afterhours_lib.zig`, with the same shape: one `Options`
value given to `addLibrary` and to `configureGame`, so include paths,
defines and config are written once. Library objects get
`-O2 -gline-tables-only` on top of the game's mode, which is passed
through only so its defines agree, and Zig's C instrumentation is turned
off for the library module.

Both are the library half of the build glue only. PCH, cache, debug
profiles and a game's own objects are `tools/afterhours.mk` and
`tools/afterhours.zig`, and the two halves compose: put `-DAH_COMPILED=1`
and the user config in that glue's defines so its PCH sees them, include
it first, and the Make library adopts its `AH_COMPILE_FLAGS` and cached
compiler, with the library's optimisation after the game's where clang
takes the last one. The Zig options use the same root and include strings
and flag names. Nothing here compiles a game unit either way.

### What is in it today

The core modules that proved the mode end to end, the UI context with
the action enum taken out of it, and the immediate-mode widgets over it.
Autolayout, drawing, graphics, input, files and theme I/O, JSON and
settings, audio and capture, the ECS non-template half,
`ComponentConfig` and rendering move separately.

| Unit | Bodies | Stayed inline |
|---|---|---|
| `color` | HSV, hex strings, luminance, contrast, WCAG, auto text colour, contrast search, font weight | `constexpr` constructors and channel arithmetic: darken, lighten, lerp, opacity, mix, brightness |
| `compression` | stored-block compressor, the whole inflater and its `BitReader` and `Huffman` types | nothing |
| `hash` | the `core_hash` loop | the two constants |
| `local_time` | `to_local_time`, `local_time_now`, and `<ctime>` with them | weekday and month names |
| `ui_context` | `UIContextCore`: focus and its origin, tabbing and scopes, input gates, selection, deferred work, the shortcut walk | trivial accessors, `is_input_allowed`, the mouse press and click questions hit testing asks per widget, and everything that names the host enum |
| `ui_component_init` | defaults, label, visuals, layout, accessibility, config validation | the one-line `apply_*` helpers the compiled `apply_visuals` inlines, and `UIStylingDefaults` accessors |
| `ui_imm_primitives`, `ui_imm_layout`, `ui_imm_controls`, `ui_imm_value`, `ui_imm_containers` | div through dropdown: stacks, tray, alert, button, checkbox, slider, stepper, rating, tabs, segmented control | `vsplit`/`hsplit`, whose N is the return type; `checkbox_group`, whose Size is the caller's bitset |
| `ui_menu`, `ui_color_swatch`, `ui_grid`, `ui_prompt_bar`, `ui_line_chart`, `ui_setting_row`, `ui_profiler` | menus and popovers, colour panels and editor surfaces, grid, prompt bar, chart, the named setting rows, profiler panel | disclosure, tree view and settings presets, which are the caller's data and callbacks; decorators, which return a lambda; the colour hex field, which is a text input |
| `ui_text`, `ui_virtual_list` | graphemes, UTF-8 validity, wrap, ellipsis, selection geometry and the wrap memo; the windowed list and its retained index | the decode helpers a hot loop calls; `JoinedRuns`, whose slice the compiled wrap inlines; the list forwards, which are the caller's callbacks becoming borrowed ones |
| `ui_modal`, `ui_toast` | the modal panel and every dialog preset; toast creation and layout | escape, backdrop and focus-trap systems, which name the host enum; the prompt's text field, which arrives as a function pointer |
| `e2e_ui_commands` | UI command registration, and the command systems it constructs | the command headers themselves, which a consumer still parses; every other command pack |

The first four are `core`. Colour lives under `plugins/` and is core anyway,
because the drawing helpers call it and a backend-only game should not
have to build the UI to get a colour. Logging is not here: moving it out
of the core template path is its own change, with its own sink design.

`ui_context` is the first `ui` unit, and it sets the shape the widgets
follow. `UIContext<InputAction>` is still the component, still final, and
still the only thing a singleton holds; it derives from `UIContextCore`,
which is deliberately not a `BaseComponent`, so there is no second
component id for `has_child_of` or a singleton to find beside it. Compiled
code takes `UIContextCore&` and, where it needs input, a `UIActionPort`:
function pointers into the shell, made per call and never stored. Not a
frame's answers computed up front, because `pressed()` consumes and who
asks first is the behaviour, and not a name lookup either, because an
alias like `MenuBack = Escape` has no name to find. The port also answers
whether the enum carries an action at all, since code guarded on
`WidgetNext` existing must leave the `WidgetDown` nested under it
unconsumed. `tests/compiled_ui_check.py` builds the UI suites through the
glue and again header-only and requires the same output; a subsystem that
moves adds its suite there.

The widgets followed it. Every immediate-mode template is now a forward
with the signature, defaults and deduction it had, to a core function
taking `UIContextCore&`. Most of those cores are in the library. A
caller's container is not a reason to stay a template either:
`detail::StringList` and `detail::ItemList` are a count, the container
and one function pointer, borrowed for the call, so a `vector<string>`, an
`array<string_view, 3>` and a deque link the same dropdown and nothing
allocates a list of views per frame to say so. State that keeps its own
copy of the options still makes it, on the first build only. Dropdown,
menu, popover and the colour editor ask the action port at the moment
they decide, so a closed dropdown leaves `MenuBack` alone and an open one
spends it even when the press was also outside.

What stayed a template stayed because the type is the interface, not
because the context carried an enum, and those bodies take the core too:
one per callback, data type or size rather than one per those and host
enum. The colour hex field is the one seam of its own. It is a text
input, text editing resolves its own names with a default-chord fallback,
and that core is a separate move, so the compiled panels take it as a
function pointer the shell fills in. `ui_color_swatch` is also empty on
none and PSX, because text input includes `graphics.h` for its clock and
those backends have no graphics API; a game there could not include the
header before the unit existed either.

The residual followed, and it is where two parallel moves had to meet.
Lite/46 borrowed the measure and row callbacks while the context was
still typed, and lite/40 took the action enum out while the callbacks
were still templates, so the windowed list was movable in neither change
alone and is one non-template body together. Their container work
overlapped outright, and the borrowed `StringList` stayed: one spelling,
and it does not allocate a list of views per frame where a span adapter
does. Text, the list, modal, toast and e2e registration are archive units
now, and `compiled_ui_check.py` reads the consumer object to prove the
bodies are not in it, because linking alone would pass with every one of
them still inline. It also compiles those units under sokol with e2e on,
which is the configuration that pays for them and the one that found text
reaching the sokol font helper without `graphics.h`.

What is still typed or inline is named rather than rounded off: the text
input and text area widgets, whose editing resolves action names with a
default-chord fallback (their non-template editing cores are lite/46's and
still in headers), form's text field because it is one of those, terminal
and the command picker, the modal systems that ask `MenuBack`, and the e2e
command headers a consumer parses even though the systems link. A
consumer-enum `extern template` seam is not on the list: an archive cannot
pre-instantiate an enum it has never seen, and a game already pays its own
systems exactly once.

`examples/catalog/utility/compiled_hello` builds hello both ways from one
source and one config, runs both, and times a clean build against a
touched unit. With modules this small the touched unit is expected to
move little. That is the baseline the larger moves are measured against.

## The fingerprint

An archive says nothing about the config it was built with, so
`src/lib/config_fingerprint.cpp` defines one sentinel whose type encodes
it, and every compiled unit that includes `developer.h` references the
sentinel for its own config. A mismatch is one undefined symbol at link
time with every axis labelled:

```
afterhours::detail::AFTERHOURS_config_fingerprint__link_libafterhours_built_with_exactly_this_config(
    afterhours::detail::config_fingerprint<
        afterhours::detail::compiled_abi_version<2ll>,
        afterhours::detail::backend<8ll>,
        afterhours::detail::max_components<192ll>, ...>*)
```

That is the config your unit wanted. The archive's side is the same symbol
in the archive:

```sh
nm -C libafterhours.a | grep config_fingerprint   # c++filt on ELF
```

Axes: compiled ABI version, your `AFTER_HOURS_CONFIG_ID`, backend with the
sokol graphics API, component and tag limits, entity allocation debug,
query modifications, random, single collection, single render pass, E2E,
MCP, profiling, debug, text overflow debug, macOS gestures, logging mode,
replaced `VALIDATE`, input validation, settings output, a custom
`JSON_TYPE`, sprite geometry, font atlas, sokol pool sizes, the float
tunables by their bits, all ten host types with size and alignment, raylib
version, compiler and version, standard library and version, C++ standard,
target OS, deployment target, pointer width, exceptions, RTTI, `NDEBUG`,
MSVC iterator debug level, and the address and thread sanitizers.

Three things to know about it:

* It is per unit. One file with a stray `#define AFTER_HOURS_ENABLE_E2E_TESTING`
  at the top fails by itself, dead stripping and all, which a single check
  unit would have waved through. `src/lib/config_check.cpp` is compiled
  with the game's flags and linked as a plain object on top of that, for
  the game where no unit includes `developer.h` at all. A precompiled
  header containing `developer.h` carries the anchor into the units that
  use it, checked with clang rather than assumed.
* Optimisation and debug level are not axes, because the library is built
  at `-O2 -gline-tables-only` and the game at `-O0` on purpose. `NDEBUG`
  is an axis, because it changes `VALIDATE` and assert bodies. One build
  picks one value and passes it to both sides.
* It sees what was defined when `developer.h` was included. A macro
  defined after that, or one a subsystem header derives for itself, is not
  in it. Config belongs in the config file. It also sees host type sizes
  and the logging mode rather than header text, so a game with its own
  types or logger should set `AFTER_HOURS_CONFIG_ID`.

`AFTER_HOURS_CONFIG_FINGERPRINT_EXEMPT`, defined before the first
afterhours header, drops the reference from one unit. It is for a unit that
deliberately compiles a slice of the library under another config and
shares no layout with the rest, and it is a claim its author has to be able
to defend. `src/plugins/files.cpp` on Windows is the known case in this
tree: it drops raylib and takes the none backend while including the ECS.
It is not exempted here, because that would be hiding a real disagreement
rather than fixing it; moving files into the library is where that gets
resolved.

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

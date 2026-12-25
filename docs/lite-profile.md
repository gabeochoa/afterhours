# The lite profile

afterhours can be built with `-fno-exceptions`, with `-fno-rtti`, or with
both, for core and UI work. The compiler flags are the switches for those
two, and ordinary source calls stay where they were, apart from the one
declaration a derived component now owes. `AFTER_HOURS_LITE_RUNTIME` is
the third profile and the only define: ECS, UI, graphics, and files with
no stream headers, no `std::filesystem`, no format library, no
magic_enum, and no `<chrono>` in consumer units. It is a dependency and
code-size profile, not a compile-time miracle, and it changes what a path
is, so it belongs on the command line for a whole target.

This is a tested profile, not a claim about every header in the tree. The
ordinary test suite builds and runs the flag binaries, so CI needs no
separate workflow:

- `no_exceptions_hello_test` is the catalog hello headless on raylib: a
  button, `ui::setup_with_resolution`, theme I/O in the include closure,
  and three rendered frames.
- `no_exceptions_profile_test` is one none-backend translation unit holding
  instantiated ECS and an index, the UI test harness and e2e UI commands,
  JSON, settings and the settings table, snapshot and storage codec, the
  e2e script, runner, harness, state, draw, 3D, screenshot-baseline and
  script-header parsers, level scopes, native dialog queues, jobs, the file
  watcher, `files.cpp` with sago, and `settings.cpp`.

- `no_rtti_hello_test` and `no_exceptions_no_rtti_hello_test` are that
  hello with RTTI off and with both flags.
- `no_rtti_profile_test` and `no_exceptions_no_rtti_profile_test` are one
  source built both ways: index key validation, animation track keys,
  system names through typed, group, stage, plugin, callback, lambda,
  factory, and bridge registration, a custom three-deep derived chain, an
  undeclared component, the in-tree dropdown and text-area chains,
  derived systems, exact queries, vtables, and `ComponentConfig`
  extensions through `std::any`.

- `lite_runtime_hello_test`, `lite_runtime_ui_test` (wider UI closure,
  real headless screen), and `lite_runtime_profile_test` (none ECS/files/
  JSON/clock/formatter; `files.cpp` its own unit).

Each source static-asserts that its flags really are off. Losing one in
`tests/Makefile` fails the build instead of passing quietly. The lite
binaries go further: each unit is compiled on its own and
`tests/lite_runtime_dep_check.py` reads the compiler's dependency file
before anything links, because a grep would not have caught `<chrono>`
bringing `<format>` and the streams back through one `steady_clock::now()`.
Clang `-MD` over several sources writes only the last unit's
dependencies, which is why `files.cpp` gets a file of its own. The audit's
negative control is in `make check-boundaries`: a unit that really
includes `<filesystem>` is refused, an empty dependency file is refused,
the checked formatter refuses the strings it says it refuses, and the
enum tables still hold every enumerator.

Do not mix exception, RTTI, or lite runtime settings across translation
units that share inline or polymorphic types. That is an ODR and ABI
hazard even when a linker accepts it, and binary compatibility across a
flag is not promised. The lite define is the sharpest of the three,
because `afterhours::fs::path` is a different type under it.

## What errors do

Recoverable input returns its error in both profiles:

- `parse_number<T>` and `parse_number_prefix<T>` in `src/number_parse.h`
  are `std::stoi` and friends taken apart. They call the same C `strto*`
  function, so leading whitespace, signs, hex floats, `inf` and `nan`, the
  current C locale, prefix parses such as `12abc`, and out-of-range floats
  that are too small as well as too large all keep their old meanings.
  Theme files, settings tables, telemetry ports, sound aliases, and the e2e
  parsers go through them.
- `Json::parse_result` returns the null value the
  `allow_exceptions=false` spelling always returned, the message, and the
  position yyjson stopped at. `Json::error()` carries the last parse, write,
  or access error on the document, and `Json::try_dump` refuses an infinity
  or NaN without throwing. `Json::parse` and `Json::dump` are the throwing
  wrappers they were where exceptions exist.
- Settings load and save use those two, so a malformed settings file and a
  computed infinity are a false return and a log line, with the last good
  file left alone. Comment-preserving splice checks its scanner's bounds
  instead of catching the `substr` that went past them.
- `snapshot::try_canonicalize`, `snapshot::try_add_components`,
  `storage::Codec::try_create`, and `Codec::try_migration` return the
  validation error. The old names throw it where exceptions exist.
  `try_add_components` checks every identity before any field lands, so a
  bad record no longer leaves half a component type behind in either
  profile.
- Filesystem operations use `error_code`, including directory iterator
  increments, which are the throwing overload even when the constructor was
  not. A missing resource group, an unmakeable capture directory, and a
  missing temp directory report through the return value or a log line
  rather than `std::filesystem_error`. This is also true with exceptions
  on, so a game catching that exception around files or capture setup will
  stop seeing it.
- An e2e script typo fails its command. Bad click coordinates, a bad draw
  call count, a non-integer `set_state`, and a non-numeric `assert_ui`
  property used to throw past the command and usually past the runner.

Programmer errors abort without exceptions, after printing the message.
There is no sentinel for `Json::get<int>()` on a string, `Json::at()` on a
missing key, a negative JSON index, an iterator from another document,
`Library::get` on an unknown name or handle, or a modal or toast root
nobody initialized. With exceptions those keep their old exception types.
`Library::get` now says `Library: unknown name` rather than borrowing
`map::at`'s message. Check `is_*()`, `contains()`, or a settings table
before reading a document you did not write: a `from_json` that reaches
straight for `j["width"].get<int>()` aborts on a string in this profile,
where the settings guard used to catch it.

Allocation failure aborts too. So do the checked standard library accesses
behind those APIs, an empty `std::function`, and a command-line flag with
no number in it, whose parser has nowhere to return an error to. Callbacks
must not throw: level-scope cleanup, native dialog backends, jobs, settings
serializers, and custom e2e parsers keep their guards where exceptions
exist and are simply called where they do not.

`-fno-exceptions` does not make a prebuilt standard library
exception-free. Thread creation and `std::random_device` can still try to
throw out of line on an operating system failure, and letting that cross a
no-exceptions frame terminates in practice. Compile-time `std::format`
strings, containers, and streams without an exceptions mask are in the
profile on the same terms as allocation: ordinary failure is state or a
return value, exhaustion is fatal.

The Vulkan textured-quad stub returns `false` in both profiles. It always
returned `bool`, its callers already have a no-blur path, and it marks the
pipeline failed so the error does not repeat every frame.

Sago is patched locally in `vendor/sago/platform_folders.h`. A user with no
home directory, a relative XDG path, or a Windows known folder that will
not resolve has no path to return, and the files constructor asking has no
error channel, so without exceptions it prints the upstream message and
aborts rather than inventing a folder. A malformed Linux `user-dirs.dirs`
line is skipped by bounds checks in both profiles.

## Without RTTI

The five direct RTTI expressions are gone in every profile, not
conditionalized. One path means a missing declaration shows up in the build
you develop in.

A component that derives from another component declares it next to its
definition, before anything adds or queries it:

```cpp
struct MyDropdown : ui::HasDropdownState { ... };
template <> struct afterhours::component_base<MyDropdown> {
  using type = ui::HasDropdownState;
};
```

That is what `has_child_of`, `get_with_child`, and a system with
`include_derived_children` walk. It is a trait rather than a nested alias
because an alias is inherited, and an undeclared type deriving from
`HasDropdownState` would quietly claim `HasCheckboxState` and be missed by
half the queries. Without a declaration a component is found by its exact
type and by nothing else. That is the interface change, and it is silent
where `dynamic_cast` used to find it, so search a game for components
deriving from components when bumping. In tree, `HasDropdownState`,
`HasNavigationBarState`, and the templated text area declare theirs.
Queries and singletons were exact before and stay exact. One chain only,
because two component bases already mean two `BaseComponent` subobjects,
and the declared type must really be a base.

Ancestry is answerable from the component slot, which is the identity an
erased `BaseComponent*` no longer carries. `child_of<Base>(ptr)` still
answers when both types are known at the call and is a compile error
through an erased pointer, rather than a quiet false.
`components::component_is_a<T>(id)` is the slot question. Bases are type
tokens rather than component ids, so declaring ancestry spends no ids on
intermediate types and moves nobody else's id.

System names are captured. `System<Components...>` names itself for its
component pack at construction, and a typed registration overwrites that
with the derived type before erasure, so
`register_update_system(std::make_unique<MySystem>())`, the other phases,
groups, stages, and `PluginContext::add_system` profile under the name
they always did. An unregistered system has the weaker pack name, such as
`afterhours::System<Health>`. One erased to `unique_ptr<SystemBase>`
before registration keeps whatever it was captured with;
`named_system(std::make_unique<MySystem>())` is for factories that erase on
the way out, and the lambda, motion, and UI bridge factories use it. A
`name()` override still wins. Names are the compiler's `type_name`
spelling rather than a demangler's, so a profile consumer matching whole
strings across compilers should match a substring.

Index validation carries a token for the whole `Index<C, Key>`, captured
before erasure, so a wrong key type and a hand-stuffed wrong index both
come back empty with the old log line. Animation track keys salt with
FNV-1a over the compile-time enum name. Those keys are internal map keys
and are never written down, but two same-named enums in different anonymous
namespaces share a name and would share tracks where `typeid` kept them
apart.

`-fno-rtti` does not remove vtables, virtual dispatch, or virtual
destructors, and the profile test deletes a derived component through its
base to say so. Apple libc++ gives `std::any` a fallback identity, which
`ComponentConfig` extensions use; MSVC behavior is not claimed. Type
tokens are inline variable addresses, on the same terms as static
component ids: a hidden-visibility shared library can hold its own copy of
both, so neither passes types across that boundary.

## The lite runtime

Define `AFTER_HOURS_LITE_RUNTIME` for the whole target; it composes with
both compiler flags, neither required. Tested consumer units parse no
`<filesystem> <format> <fstream> <sstream> <iostream> <istream> <ostream>
<regex> <iomanip> <print> <chrono> <thread> <future>`, fmt, magic_enum, or
cpp-httplib. libc++ internals behind `<string>`/`<vector>` are not promised
away.

`afterhours::format_text` is `std::format` ordinarily, a compile-time-checked
`{}` formatter here: indexes, braces, fill/align, sign, `#` on integers,
zero pad, width, precision, `s d c b B o x X e E f F g G a A p`; floats via
`std::to_chars`. Refused: locale, debug, nested width/precision, `#` on
float, non-ASCII fill, width/precision past 4096. Width counts bytes. Game
types join via `lite_formatter` (`{}` only). UI includes no fmt in either
profile; unspecced float `1e+06` where fmt said `1000000`.

Paths are `afterhours::fs::path` — the main interface break: no conversion
to `std::filesystem::path`, `string()` is the way out. Subset in
`src/file_system.h` (join/parts/lexical/canonical/status/iteration with
`skip_permission_denied`/equivalence/stamp/temp, `error_code` meanings kept);
no permissions, copies, hard links, space, or relative paths. Directory
entries are read on open, so sweeps can delete while walking.

Unicode: Windows storage UTF-16, narrow strings decoded UTF-8 (not ANSI);
POSIX bytes kept. Limits: `string()` of invalid UTF-8/16 has replacement
characters; raylib narrow capture is raylib's Windows limit. Files are C
stdio in both profiles.

Enum names are written down; `requires` answers vocabulary, but count/bit/
runtime-name need one `enum_table_for<MyAction>` beside a lite game's action
enum (see `src/enum_table.h`). Undeclared is a compile error; ordinary builds
keep magic_enum. Other introspection is out.

`<chrono>`: `steady_now_ns()`/`time_span` (`src/monotonic_clock.h`) instead;
`log_once_per` still takes a chrono duration if you included it, or a
`time_span`. Calendar time not claimed. Profiling keeps `steady_clock`
ordinarily, counts ns here.

Stream operators are ordinary-profile only (Dim/Size/ComponentSize/Axis/
AxisArray/Resolution, JSON streams); `ui::to_string(Size)` keeps `{:g}`.
Invalid Dim/Axis says `Unknown`.

E2E, MCP, telemetry, translation, settings, and `capture_async` refuse the
define; `AFTER_HOURS_ENABLE_E2E_TESTING` with it errors in `config.h`. A
replaced logger owes a `time_span` `log_once_per` and a non-`std::format`
formatter.

## What is not claimed

- Translation. `fmt::vformat` takes translator strings, and a typo there
  must render the raw string. Without exceptions fmt cannot hand that error
  back, so the plugin still has its try block.
- The MCP server. It reads untrusted JSON straight into `get<T>()` and game
  handlers, so parsing the envelope recoverably would not make a malformed
  request recoverable.
- Telemetry beyond its port parser, which is fixed: cpp-httplib and
  `std::random_device` are not in the tested unit.
- `capture_async`, whose `std::async` and `future::get` report out of line.
- Settings through bitsery or a game-supplied `JSON_TYPE`. The game supplies
  that library, so afterhours cannot promise its error behavior.
- The e2e app shell and unseeded `RandomEngine`, audio backends,
  pathfinding threads, and every other plugin not named above. Most have no
  exception syntax left, which is not the same as being tested.
- Sokol, PSX, Vulkan, web, and MSVC builds of the profile. The tested
  backends are raylib and none on macOS CI. In particular the Vulkan stub's
  return is not compiled by macOS CI, which refuses that backend, and MSVC
  `/EHs-c-` and `/GR-` standard library behavior, `std::any` included,
  needs its own run before anyone claims it.

The lite runtime's own list is shorter and sharper. Sokol, PSX, Vulkan,
web, and MSVC are not tested units: the backend signatures name `fs::path`
in all of them and the Windows path arm is cross-compiled, but no CI run
executes it, and libstdc++ and MSVC condition variables may yet drag
`<chrono>` in where Apple libc++ does not. Audio, models, asset packs,
native dialogs, jobs, pathfinding, bug notes, file watching, and every
other plugin not named above are not claimed either, however clean some of
their headers look.

Own containers and a freestanding build are not this profile. `std::string`,
`std::vector`, `std::function`, `std::optional`, and the rest are still
the public interface, and replacing them would be a fork rather than a
profile.

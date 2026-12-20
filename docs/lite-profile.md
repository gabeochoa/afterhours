# The lite profile

afterhours can be built with `-fno-exceptions` for core and UI work. The
compiler flag is the switch. There is no afterhours define to keep in sync
with it, and ordinary source calls stay where they were.

This is a tested profile, not a claim about every header in the tree. The
ordinary test suite builds and runs two binaries with the flag, so CI needs
no separate workflow:

- `no_exceptions_hello_test` is the catalog hello headless on raylib: a
  button, `ui::setup_with_resolution`, theme I/O in the include closure,
  and three rendered frames.
- `no_exceptions_profile_test` is one none-backend translation unit holding
  instantiated ECS and an index, the UI test harness and e2e UI commands,
  JSON, settings and the settings table, snapshot and storage codec, the
  e2e script, runner, harness, state, draw, 3D, screenshot-baseline and
  script-header parsers, level scopes, native dialog queues, jobs, the file
  watcher, `files.cpp` with sago, and `settings.cpp`.

Each source static-asserts that exceptions really are off. Losing the flag
in `tests/Makefile` fails the build instead of passing quietly.

Do not mix exception settings across translation units that share inline or
polymorphic types. That is an ODR and ABI hazard even when a linker accepts
it, and binary compatibility across the flag is not promised.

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
  `/EHs-c-` standard library behavior needs its own run before anyone
  claims it.

Own containers and a freestanding build are not this profile. `std::string`,
`std::vector`, `std::function`, `std::optional`, `std::filesystem::path`,
and the rest are still the public interface.

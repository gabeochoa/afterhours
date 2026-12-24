# Library follow-ups

The source-comment inventory below is historical and needs a current reproduction
before work starts. Line numbers may have moved. Do not regenerate resolved gaps from
old consumer pins. Original detail remains at `c93e10e:todo.md`.

## Build tests correctly

```sh
nice -n 10 make -C tests -j2 test
```

Input-injection tests need `AFTER_HOURS_ENABLE_E2E_TESTING`; otherwise widget reads
bypass injected state. Use the existing Makefile targets or
`tests/run_mouse_delta_backend_checks.sh`. Six supposed text-area defects were
misbuilt tests, not widget failures. The old request to add a test Makefile is resolved.

## Current bug and coverage pass (2026-12-19)

This is the next pass, ahead of another feature collection. The fifth gaps
collection shipped its library items, but it leapfrogged most of December 14's
fourth collection, and current consumers haven't exercised the new surface
yet. Fix the silent failures below and make the existing examples and tests
catch the important classes without adding a new test file for each one.

### Make the suite tell the truth first

- [ ] Fix stale test dependencies. A single clang call over several sources
  writes one `.d` covering only the last source, so locally editing a shared
  test, a header, or code used with `files.cpp` can rebuild nothing for
  sokol variants and other multi-source tests. The suite then runs a stale
  binary and looks green. Compile each real source separately and merge its
  dependencies, taking care not to compile an included shared `*_test.cpp`
  again as its own program. Sokol's implementation is also the same
  translation unit for roughly 35 Metal tests, so build and link it once.
- [ ] Replace the compile-only backend smoke in CI with a small linked
  consumer sweep. CI currently compiles `ah.h` with `-c` for none, raylib,
  and sokol, while the Windows job runs only three JSON-related tests. The
  sweep should link the graphics backend and commonly used plugins and call
  public entry points that consumers actually use, including capture,
  sound, input, files, and crash reporting where the backend supports them.
  Don't rerun the whole suite for every backend; the shared raylib/sokol
  cases already cover behavior, and this job is for missing symbols and
  backend-only breakage.
- [ ] Build `examples/web` with real Emscripten in CI and make the example
  install the crash handler. It isn't in `examples/run_all_as_tests.sh`
  today, and it builds only because it doesn't include the broken header a
  real game needs.
- [ ] Add one representative consumer compile with the library on `-I`, not
  `-isystem`, under strict warnings such as `-Wshadow -Wconversion`.
  Catalog examples already request those warnings, but system-header
  treatment suppresses them inside the library. Fix the reported library
  warnings or keep an explicit, reviewed allowance list; don't turn every
  example strict until this one compile is clean.

### Silent correctness bugs

Each bug belongs in the test that already owns its area. The entity, JSON,
headless-time, compression, and sokol-screenshot checks were reproduced red
during scouting; the sound and web items were verified from current source
and the installed Emscripten header.

- [ ] Release cached entity membership on removal. Membership lists in
  `src/core/entity_collection.h` own `shared_ptr`s, so
  `delete_all_entities(false)` and `reset_for_new_session()` keep deleted
  entities alive until a later query rebuilds that component. Check cleanup,
  level teardown, and entity-list replacement through the same ownership
  lens. Existing index answers for these paths passed during scouting, so
  don't rewrite the index on suspicion. Extend
  `tests/entity_membership_test.cpp`; PR #518 predates the collection
  rewrite and needs rebasing rather than trust.
- [ ] Make `Json::value(key, "fallback")` own its string. It currently
  deduces `const char*` in `src/plugins/json.h` and returns a pointer into
  the yyjson document, exactly the shape an nlohmann migration stores past
  the parse. Explicit `get<const char*>()` and `get<std::string_view>()`
  can keep borrowing. Extend `tests/json_test.cpp`.
- [ ] Use the real Emscripten callstack API in
  `src/plugins/crash_handler.h`. Current Emscripten declares
  `int emscripten_get_callstack(int, char*, int)`, while the library calls
  a legacy no-argument form and `tests/web_sim/emscripten.h` declares that
  friendlier shape. Three web consumers carry shims. Correct the mock as
  well as the code; a mock easier than the platform is worse than no test.
- [ ] Make `sound_system` reach the sokol mixer. The thin wrappers in
  `src/plugins/audio_helpers.h` work on raylib and sokol and have safe stub
  answers, but nearly every playback, loading, pool, bus, pause, and voice
  call in `src/plugins/sound_system.h` is gated to raylib. A sokol game
  therefore gets no aliases, bus volumes that do nothing, and a silent
  plugin even though its mixer can play sound. Keep the backend-specific pan
  conversion. Extend the shared `tests/audio_engine_test.cpp` so it drives
  the plugin and drives the sokol mixer buffer, not only the wrappers.
- [ ] Define sokol `graphics::take_screenshot`. The public call references
  `metal_take_screenshot`, which doesn't exist, so calling it fails to link.
  Headless capture already knows how to read the offscreen canvas. A
  windowed swapchain may still need an honest warning and a render-texture
  workaround; don't pretend a window capture happened. Extend
  `tests/sokol_capture_test.cpp`.
- [ ] Make `compress_data` compress. `src/compression.h` emits stored
  DEFLATE blocks, so round-trips pass while a save doesn't get smaller and a
  web consumer had to write its own pre-pass for storage quotas. Emit real
  fixed-Huffman matches, keep stored blocks when they'd be smaller, and
  cross-check our output through raylib. Extend the shared
  `tests/files_misc_test.cpp` with a save-shaped payload and incompressible
  data across a block boundary.
- [ ] Give headless raylib a frame time and FPS. Its simulated clock works,
  but `get_frame_time()` and `get_fps()` still ask a window that never
  opened and read zero, forcing consumers to keep a second clock for HUDs
  and E2E expectations. Derive both from the simulated step and extend
  `tests/headless_time_test.cpp`.
- [ ] Let games observe timer and trigger fires. `TriggerUpdateSystem`
  advances a due trigger and discards the result, while an auto-reset timer
  resets itself in the same system call and is never ready afterward. The
  timer example also advances its trigger manually, so its 1.5-second
  trigger fires at 0.8 seconds; asserting only the final count hid that.
  Record pending fires for the game to consume, preserve overshoot, keep
  manual use from seeing a fire twice, and assert timing in both
  `tests/timer_test.cpp` and the catalog example.
- [ ] Clean up consumer-facing warnings. Rename the shadowing `step`
  parameter in `src/plugins/animation/track.h`, and make non-template helpers
  in public headers `inline` rather than `static`, starting with
  `src/plugins/color.h` and `src/plugins/texture_manager.h`. Single-unit
  backend implementation headers don't need the same treatment.
- [ ] Rotate sokol text in the batched renderer, or explicitly document why
  it remains unsupported. Text effects correctly follow plain text, but
  plain batched sokol text still doesn't turn at all; see
  `docs/text-effects.md`. This is larger than the items above and shouldn't
  block the first sweep.

### Keep coverage important, not just numerous

The repo has 463 test files and 169 example C++ files, but count alone isn't
the problem. Many short tests are backend variants of one shared case or
compile-out proofs for a configuration that can't share a binary. Deleting
them for appearances would lose real coverage.

- [ ] Default to extending the existing owning test. Add a file only for a
  genuinely new area or a configuration that needs its own binary.
- [ ] Drive the layer consumers use. Wrapper tests missed a silent sound
  plugin, a declaration missed a missing screenshot symbol, and round-trips
  missed compression that didn't shrink anything. Assert the observable
  result: audible mix, written PNG, smaller save, expired weak pointer,
  correct time.
- [ ] Treat examples as consumer proofs, not smoke decorations. They should
  install ordinary facilities such as crash reporting, use public calls, and
  assert timing or output rather than only a final count. Keep catalog
  discovery strict so a new example can't quietly opt out, and bring the web
  example under CI.
- [ ] Measure compile cost and behavioral duplication before pruning. Remove
  or fold tests only when another test guards the same behavior, a test
  mirrors its implementation, or no code change can make it fail. Keep
  backend variants, disabled-configuration proofs, and awkward guards such
  as `config_size_test` while the hand-maintained override list remains.
- [ ] Prefer shared build products and a small backend matrix over more
  binaries. A fresh CI suite already takes tens of minutes; the shared sokol
  object and one linked sweep should buy back time before anyone proposes
  consolidating the 191 UI-harness binaries, whose isolation may be doing
  real work against global state.

### After this pass

These came from the same review, but they aren't bug-sweep work:

- [ ] Bump Cartographer first, then the other active consumers. Cartographer
  was active on December 19 but still pinned before the fifth collection,
  while Mailboy, Pharmasea, Replant, Pong, and Tetr were on early-December
  pins. WM's labs found two bugs and a 453ms text blur within hours, so real
  adoption is likely to teach more than another speculative API round. The
  fifth collection's items 27 and 28 stay consumer work.
- [ ] Decide whether web is shipping soon enough to fund as a project. The
  pieces are E2E parity, durable IDBFS or `localStorage` persistence,
  WebGL2 depth and canvas-blending defects, cursor hiding, deferred jobs
  without COOP/COEP, download/upload helpers, and HTTPS telemetry instead of
  the clone Cartographer and Mailboy share.
  `docs/web-decision.md` takes a position and sequences the pieces: one gate
  slice now, the program when a game names a release.
- [ ] Remeasure Mailboy before optimizing. Its compound-widget entity cost,
  unconditional UI passes, colour-only render targets, and unbatched render
  default are still the best-measured performance asks, but December 19's
  parity work may have changed the default-renderer answer.
- [ ] Settle the game runner separately from Replant's non-ECS question.
  Pong and Tetr justify revisiting startup and the main loop; standalone
  facades for every plugin still have only one consumer in that shape.
- [ ] Triage the 41 open PRs, mostly November 3D and editor work. Re-land
  what a current consumer needs and close the rest rather than letting each
  entity or backend change make the pile less mergeable.
- [ ] Keep the afterhours-online session layer and GNS thread-safety work in
  that repo. They're real, but they shouldn't compete with this library
  pass.

## Pending consumer work

- D2/D16: obtain current minimal reproductions for ordinary row expand and nested
  percent sizing before changing the solver. Existing covered cases pass.
- D7: recheck nested-scroll visibility on the affected consumer/backend. Separate
  decoration clipping from hidden children and unresolved content heights.
- D9: document font coverage and register needed ranges/fallbacks. Non-ASCII text
  is not automatically present in an atlas; do not infer a renderer failure from a missing glyph.
- D10: verify layout, measurement and pointer injection share logical coordinates
  through HiDPI/headless conversions. Public conversions need explicit units.
- D14b: disabled text darkens separately from disabled backgrounds; disabled_opacity
  affects the latter. Unifying appearance is a separate reviewed visual change.
- D21/D29: portable OS appearance, window-focus and global-hotkey integration need
  explicit availability and platform lifecycle. Keep app policy outside adapters.
- D22: exit retention, stagger/delay, value-change triggers, shimmer and drag-to-spring
  transitions remain candidates. Existing animation APIs cover ordinary hover/press/appear/loop.
- D23: consider Tween/AnimatedValue convenience, synchronized scrolling and font tiers
  that respect Adaptive zoom. Virtual lists already exist; do not rebuild them.
- D25: recheck subtree hover and hit-test exclusion against current APIs and consumer
  behavior. Hover policy must not silently change the meaning of explicit opt-outs.
- D27: scroll anchoring/preserve-on-prepend and next-offset/velocity hints need review.
  Scrollbars, virtual rows and keyboard reveal already exist.
- D28: retained-layout/dirty-skip needs a measured workload and complete invalidation.
- D38: decide whether groups should use arrows internally and Tab between groups while
  keeping children pointer-focusable. Tray structural skipping must not override public
  skip-tabbing intent. Keyboard scroll-into-view was subsequently implemented.
- D32: slider knob compression, crowded tab labels and hard breaks inside long words
  remain low-priority presentation/layout questions.
- Split region `{size, config}` pairs remain deferred because `restyle` already covers
  styling. Add them only if real callers need the locality.
- E2E setup must register UI commands. Do not delete registration just because all
  callers are downstream; improve diagnostics or the common setup contract.
- Recheck historical text-area Cmd bindings, selection, clipboard, undo and pointer
  placement against current implementation. The old blanket missing-feature claim is stale.

## Cartographer gaps (2026-11-23)

Filed by cartographer while adopting 7e7fd4f, then rechecked against this main (12c17a82); items already here were dropped. Cartographer evidence (file:line) is in its `docs/engineering/afterhours_gaps.md`, section "Found adopting 7e7fd4f".

- [cartographer] **Mouse press edge seen by one caller per frame.** `input::is_mouse_button_pressed` keeps `static bool prev[8]` inside the function (`plugins/input_system.h`, both branches), so a second caller in the same frame gets false and a caller that skips frames sees a stale press. Keep the previous-frame state in the collector, updated once at frame start.
- [cartographer] **`measure_text` ignores the default font.** `draw_text` now uses the `set_default_font` face (#446), but the raylib backend's `measure_text` still calls `raylib::MeasureText` with raylib's font, so widths don't match drawn text. Measure with the same face and spacing `draw_text` uses.
- [cartographer] **The mouse misses the injection fix keys got.**
  - `graphics::is_mouse_button_*`, `get_mouse_position` and `get_mouse_wheel_move` call the platform directly, while the key functions go through `test_input`.
  - In test mode, `input::get_mouse_delta` and `is_mouse_button_down` fall back to the real OS mouse whenever the injector is inactive, so touching the trackpad changes a test.
  - `set_mouse_position` overwrites the delta instead of adding to it, and `consume_mouse_delta` clears it on the first read.
  - Ask: in test mode the injector always answers (parked or last scripted position, no delta, buttons up), and the delta adds up until frame reset. Cartographer parks the mouse at (-10000, -10000) every frame and keeps its own delta to work around this.
- [cartographer] **Headless `get_time()` is wall-clock.** The headless backend simulates dt, but `get_time` is `raylib::GetTime()`, so shader animation differs between screenshot runs. Return the sum of simulated dt (honouring `fixed_dt` and time scale).
- [cartographer] **`right_down` / `right_up` e2e commands.** `test_input::set_right_button_down` exists, but no built-in command drives it, unlike `middle_down` / `middle_up`. Cartographer registers its own for right-drag camera look.
- [cartographer] **The runner's current and next script.** Script paths are private and the reset callback takes no arguments. Expose `current_script()` (`{index, path, name}`) and pass the next script to the reset callback. Cartographer re-lists the test folder to read the next script's `# spawn:` header before reset.
- [cartographer] **Cursor mode wrapper.** No cursor wrapper exists. Add `graphics::set_cursor_mode(Free | Hidden | Captured)` (no-op when unchanged) and `get_cursor_mode()`; on sokol, `sapp_lock_mouse` / `sapp_show_mouse`.
- [cartographer] **Multi-click tracker.** The click counter lives only inside `text_input`. Add `input::MultiClick{max_interval, slop}` with `update(pressed, pos, now)` returning the count, like `input::Repeat`. Cartographer hand-rolls double-click for its map Hand tool.
- [cartographer] **Music stream wrappers.** Sound aliases are wrapped now; music is not: `PauseMusicStream`, `ResumeMusicStream`, `SetMusicPitch`, `SetMusicPan`, `GetMusicTimePlayed`, `SeekMusicStream` in `audio_helpers.h`, with none-backend stubs.
- [cartographer] **Cylinder between two points, and world to screen in content size.**
  - Solid `draw_cylinder` takes only a base, while `draw_cylinder_wires` takes start and end points; add `draw_cylinder_ex(start, end, r0, r1, sides, color)`. Cartographer makes 16 raw `DrawCylinderEx` calls.
  - `get_world_to_screen` uses the window size, which is wrong when drawing into the render texture; take `w, h`, defaulting to the content size.
- [cartographer] **Texture update and unflipped readback.** Add `update_texture_rgba(tex, pixels, optional rect)` and `read_texture_rgba(tex, optional rect, flip = false)`. `capture_render_texture_rgba` always flips. Cartographer has 5 raw `UpdateTexture` and 19 `LoadImageFromTexture` calls, mostly map layers that must not flip.
- [cartographer] **Cursor motion and typing for hand-drawn text fields.** `edit_command_from_keys()` covers edit commands only. Arrows, word jumps, Home/End, Shift selection and typed characters live inside the imm widget. Add `motion_from_keys(state)` / `insert_typed_chars(state)` or one `edit_line_from_keys(state)`. Cartographer copied them into a 115-line `text_field.h`.
- [cartographer] **Default logger gaps.**
  - `log_once_per` is an empty function in the default logger ("For now, once per logging is disabled"), so it silently does nothing.
  - There is no runtime minimum level.
  - raylib `TraceLog` output bypasses `log_sink_fn`.
  - Ask: implement `log_once_per`, add `set_log_level`, and add a backend log route that writes through `log_*` and the sink. Cartographer replaces the whole logger to get these.
- [cartographer] **Render scale fixed at init.** The raylib windowed backend sets the render scale and render texture once in `init`, so a window that grows or changes DPI keeps the start-up scale. Add `resize_render_target(logical_w, logical_h, scale)`, which reallocates the texture and updates both copies of the scale. Cartographer patches them by hand on Windows.
- [cartographer] **Small helpers (lower priority).**
  - stateless `random::hash01(x, y, salt)` and `value_noise` (particles has a private one; Cartographer has 6 copies);
  - `smoothstep`, exponential `damp`, `wrap_angle` / `lerp_angle`;
  - `process::relaunch_self(args)` for restart-to-apply.

## Resolved historical reports

D1 alpha blending; D3 overlapping click priority; D4 NoWrap default; D5 missing-child
crashes; D6 ellipsis nontermination; D6b real-renderer harness; D8 label wrap; D11/12
text-input styles/placeholder; D13 menus/popovers; D15 pixel radius; D17 text sizing;
D18 shared wheel reads; D19 HiDPI headless capture; D20 mipmaps; D24 unreproduced
widget reports; D26 control filtering/wrapping; D30 split/container widgets; D31 styled
wrap/weight; D33–37 focus and input fixes. Revalidate consumers before deleting adapters.

The hello-world pass added string configs, min/max sizes, splits, UI setup/default
input actions, theme files and `ui::run`. Window presentation and catalog dependency
tracking were fixed after screenshots of offscreen textures missed both defects.
Layout caching, mass setter renaming, a mandatory Widget trait and a prelude namespace
were not part of that pass. Research is consolidated in [the roadmap](docs/roadmap.md).

## Source-comment candidates

These retained notes include informational workarounds and possibly completed work;
they are not a claim that every listed API is still missing.

### Core

### Library (`src/library.h`)

- Line 101: Feature; Random Generator; Random generator is stubbed out; always uses index 0 instead of a proper random selection from matched results

### Bitset Utilities (`src/bitset_utils.h`)

- Line 90: Code Quality; Combine Functions; Two related utility functions should be merged

### Developer Tools (`src/developer.h`)

- Line 68: Architecture; Code Organization; Developer tools should be moved to a dedicated file

### Plugins

### Color (`src/plugins/color.h`)

- Line 177: Architecture; Vector Type Abstraction; Consider using `#ifdef VECTOR_TYPE` to avoid hardcoding vector type

### Texture Manager (`src/plugins/texture_manager.h`)

- Line 52: Code Quality; Duplicated Code; Code was copied from transform component; should be refactored to share
- Line 88: Feature; Text Alignment; Need support for `InnerLeft` and `InnerRight` alignment options

### AutoLayout (`src/plugins/autolayout.h`)

- Line 575: Configuration; Fallback Behavior; Questioning if fallback behavior should be a configurable setting
- Line 716: Layout Logic; Flex Children; Unsure about applying sizing logic to non-1.0 flex children
- Line 812: Layout Constraint; Cannot enforce size assertions when text wrapping is enabled

### Modal (`src/plugins/modal.h`)

- Line 47: Architecture; Config Integration; Should use `ComponentConfig` for modal configuration
- Line 317: Feature; Configuration Support; Add support for modal configuration options

### Input System (`src/plugins/input_system.h`)

- Line 106-109: Informational; macOS Workaround; `raylib::IsMouseButtonPressed` is broken on macOS because `glfwSwapBuffers` pumps the Cocoa event queue, setting `currentButtonState` before `PollInputEvents` copies current→previous. Manual edge detection via `IsMouseButtonDown` is used instead. (Active workaround, not a TODO to fix.)
- Line 236: Feature; Controller Support; Currently only using Xbox controller button names; need PlayStation and other controller icons
- Line 272: Feature; macOS Icon; Need macOS-specific icon for super/command key
- Line 482: Informational (Raylib Upstream); `KEY_MENU` maps to the same value as `KEY_R`. Raylib 5.5 adds `KEY_MENU` for Android; potential upstream conflict.
- Line 643: Feature; Mouse Position; `get_mouse_position()` is not implemented ("good luck")
- Line 772: Feature; Configurable Deadzone; Gamepad deadzone (0.25) is hardcoded; should be user-configurable
- Line 894: Architecture; Singleton Query; `get_input_collector()` should use a singleton query pattern
- Line 904: Architecture; Namespace; Input system struct should be moved out of the `input` namespace

### E2E Testing

#### Input Injector (`src/plugins/e2e_testing/input_injector.h`)

- Line 10: Architecture; Input Parity; E2E input injector should match 1-to-1 with the UI input system to share code

#### Pending Command (`src/plugins/e2e_testing/pending_command.h`)

- Line 111: Design Decision; Error Handling; Should pending command failures throw exceptions or auto-fail?

#### Runner (`src/plugins/e2e_testing/runner.h`)

- Line 129: Feature; Plugin Registration; Add a way for plugins to register their own e2e testing commands

#### UI Commands (`src/plugins/e2e_testing/ui_commands.h`)

- Line 66: Feature; Conversion Helper; Add a `gen_lambda()` helper for entity conversion
- Line 367: Feature; Slider Calculation; Calculate percentage from slider min/max when `HasSliderState` supports it
- Line 410: Feature; Wait + Click; Add wait and option-click logic for e2e tests

### UI System

#### Context (`src/plugins/ui/context.h`)

- Lines 3-9: Architecture; C++20 Concepts; Consider using C++20 concepts for type constraints (see `e2e_testing/concepts.h` for examples)
- Line 69: Architecture; InputBitset Coupling; `InputBitset` definition should move to input system; currently creates a dependency on `magic_enum` in the UI layer

#### Theme (`src/plugins/ui/theme.h`)

- Line 61: Architecture; Font Identification; Investigate using a `FontID` enum instead of strings for type safety

#### Component Config (`src/plugins/ui/component_config.h`)

- Lines 29-36: Architecture; Config Splitting; Consider splitting monolithic `ComponentConfig` into concept-constrained configs per component type (e.g., `TextInputConfig` only exposes text-input-relevant methods)
- Line 87: Design Decision; Inheritance; Should all component config properties be inheritable?
- Line 548: Code Quality; Rename; Rename method to `is_absolute()` for clarity

#### Components (`src/plugins/ui/components.h`)

- Line 114: Architecture; State Unification; Consider unifying `HasStepperState` and `HasDropdownState` since a stepper is essentially a dropdown variant
- Line 520: Code Quality; Magic Numbers; Build more confidence around how to set numeric values to avoid issues
- Line 534: Feature; Drag Groups; Consider adding named drag groups and accept-list filtering

#### Entity Management (`src/plugins/ui/entity_management.h`)

- Line 60: Feature; Element Tracking; Add a count of how many UI elements are created

#### Rendering (`src/plugins/ui/rendering.h`)

- Line 337: Performance; Caching; Rendering system needs caching for better performance
- Line 1444: Note; Self-referential note indicating TODO might not be needed

#### Core Components (`src/plugins/ui/ui_core_components.h`)

- Line 263: Configuration; Default Values; Uncertain about default spacing values (5,5 vs 10,10)

#### Systems (`src/plugins/ui/systems.h`)

- Line 69-70: Architecture; Wrong Module; Function should live inside `input_system` but doing so would require `magic_enum` as a dependency there
- Line 279: Architecture; System Filter; Should move logic to a system-level filter
- Line 367: Architecture; Tag Support; Template approach works but wishes it worked better with Tags without requiring `UIComponent` in `for_each_with`
- Line 771: Feature; Repeat Rate; Consider using a different key repeat rate for WidgetLeft
- Line 811: Feature; Repeat Rate; Consider using a different key repeat rate (duplicate context)
- Line 926: Architecture; Side Effects; Figure out if current approach will actually cause trouble
- Line 955: Architecture; Pound Define; Replace magic number validation (options > 100) with a `#define`
- Line 1177: Performance; Inlining; Consider inlining drag-tag query helpers
- Line 1200: Feature; Gen For Each; Need a `gen_for_each()` or equivalent for tag operations
- Line 1244: Feature; Deep Clone; Only flat properties (HasLabel, HasColor) are copied during drag. Dragged items with children won't render correctly; consider deep-cloning subtree
- Line 1549: Architecture; Tag Conversion; Consider converting `was_rendered_to_screen` to a tag
- Line 1552: Code Quality; Combine Checks; Combine `should_hide` and `ShouldHide` tag checks
- Line 1581: Feature; Natural Scroll; Add support for customizing scroll direction ("natural" scroll)

#### Immediate Mode Components (`src/plugins/ui/imm_components.h`)

- Line 65: Architecture; Namespace; Consider moving existing primitives (div, button, sprite, image) into a `primitives` namespace
- Line 67: Architecture; Namespace; Consider whether stateful convenience wrappers should live in a separate namespace
- Line 497: Code Quality; Button Wrapping Hack; Current approach to get buttons to wrap is a hack; needs a cleaner solution
- Line 1123: Bug; Slider Overflow; `slider_background` can overflow by ~1-2px when parent is constrained
- Line 1222: Feature; Slider Handle Height; Support custom handle height via a dedicated config field
- Line 1448: Architecture; Hot Sibling; Summary of previous label-checkbox interaction behavior that changed
- Line 1536: Feature; Tag Setter; Add a way to set tags directly from a bool
- Line 1549: Architecture; Navigation Bar; Consider making `navigation_bar` a thin wrapper around existing components
- Line 1578: Feature; Default Values; Add defaults for configuration
- Line 2304: Feature; Neighbor Styling; Make neighbor styling configurable (muted color, smaller font, etc.)

#### Text Input (`src/plugins/ui/text_input/component.h`)

- Line 227: Feature; Horizontal Scrolling; Implement horizontal scrolling when text exceeds field width

#### Setting Row (`src/plugins/ui/setting_row.h`)

- Line 295: Architecture; Reusable Component; Add a component for this instead of building one inline

#### Styling Defaults (`src/plugins/ui/styling_defaults.h`)

- Line 101: Architecture; Singleton Helper; Needs a singleton helper pattern

### Backends

### Sokol Drawing Helpers (`src/backends/sokol/drawing_helpers.h`)

- Line 209: Feature; Rotation Support; Drawing helpers lack rotation support
- Line 338: Feature; Thick Lines; Implement thick lines via quads

---

## 3D models and house_of_cards

- Examples should use afterhours, not raylib directly. The 3D examples are done.
  Still calling raylib: `headless_validation.cpp` (236 calls), `calendar_stress_test`
  (29), `drawing_3d_example` (22, partly on purpose: it checks Camera3D matches
  raylib's), `imm_visual_check` (8), `catalog/layered_input` (8), `on_draw_example`
  and `catalog/ui/split_layout` (2 each).
- `plugins/color.h` defines its helpers `static` in a header, so every file that
  includes it warns about the ones it does not use (about 20 warnings per
  example). Make them `inline`.
- Once examples are backend-neutral, build most of them on every backend as a test
  sweep, so a library change that breaks one backend shows up without a game.
- Make every plugin backend agnostic. Plugins still include raylib headers inside
  `namespace raylib`, name raylib types, or are raylib-only; the worst spots are
  marked `TODO(backend-agnostic)` (`grep -rn "TODO(backend-agnostic)" src`). The rest
  show up as `#ifdef AFTER_HOURS_USE_RAYLIB` branches under `src/plugins/`.
- Shaders as files: keep `.glsl` sources in the repo and generate a committed header
  from them (games still ship nothing at runtime; a test checks the header is
  current). Do it with the multi-backend move: sokol needs `sokol-shdc`, which takes
  `.glsl` files and generates per-backend headers. Today's GLSL 330 strings in
  `models.h` and `house_of_cards.h` are raylib, desktop GL only.
- Lit cards: shadows. Cards neither cast nor receive them; cartographer's shadow
  pass would need a card depth pass. Blending normals between views softens
  flat-shaded faces (arch_gate: 4.5% lit colour error against 1.6% unlit).
- Real model near, cards far: route each copy by `Lod` to `InstanceBatcher` or to
  cards; use `hoc_compare` to pick the swap distance.
- LOD chains the game author defines: any number of levels, each with its own
  representation (full model, a low-detail model, cards, or nothing) and its own
  switch rule. `Lod` already takes any number of thresholds but only returns a
  level number, with one shared margin; the author still maps levels to models by
  hand. Add per-threshold margins, how a swap happens (instant, cross-fade or
  dither), and something that takes the chain and draws each copy at its level.
- `ModelLibrary` lazy and streamed loads (register now, load within a per-frame time
  budget) with a low-detail fallback; replaces about 150 lines in cartographer.
- Low-detail model generation in `tools/`, moved from cartographer's
  `mesh_decimate.h` and its tool.
- `raycast_model(ray, model, transform)`: nearest hit across every mesh.
- Cards: alpha-to-coverage edges under MSAA, and cheaper card pixels (they lose to
  real models below a few thousand copies).
- cartographer (note only, not fixed): `shadow_pass::draw_instances` puts an empty,
  never-written buffer in `mesh.vboId[4]`, which is the tangent slot, and deletes an
  existing tangent buffer there. The buffer reuse it was meant for does nothing.
- `InstanceBatcher` finds a model's group with a linear scan, assuming few
  distinct models. With hundreds, every `add()` scans far. Marked `TODO` in
  `models.h`; measure, then consider a model-to-index map (keeping first-seen
  draw order) or caching the last group hit.
- `model_transform` costs one sin, one cos and six multiplies per copy; it cannot
  be `constexpr` (std::sin/cos are not constexpr before C++26). The real saving is
  not recomputing it: static props should keep their matrix in their component and
  use `add(model, matrix)`. Say so in the docs, and maybe add an overload taking a
  precomputed cos/sin for things that spin.
- Pi literals: `audio_helpers.h`, `animation/spring.h` and
  `animation_presets/effect_presets.h` hard-code `3.14159265...`. Use
  `std::numbers::pi_v<float>` (as `polyline.h` does) or `DEG2RAD`.
- `config_size_test` fails: `sizeof(ComponentConfig)` is 1544, expected 1536. Already
  failing at `4c86b3a`, so a field was added without merging it in `apply_overrides`
  and updating `kExpectedSize`. Every other test in `make -C tests test` passes.

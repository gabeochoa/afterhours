# Optional plugin APIs

All paths below are relative to afterhours. Include only the APIs you use.

## Terminal

Include `src/plugins/terminal/terminal.h`. Own a `terminal::Console` and register synchronous callbacks:

```cpp
terminal::Console console;
console.add_command({"greet", "Say hello", [](terminal::Arguments args) {
  if (args.size() != 1) return terminal::Result{"Usage: greet <name>", false};
  return terminal::Result{"Hello, " + args[0]};
}, {"world", "player"}});
console.execute("greet world");
```

Or register a struct with `console.add_command(std::make_unique<MyCommand>())`. Inherit `terminal::CommandBase` and override `name()` and `help()` returning `std::string_view`, plus `run(Arguments)` returning `Result`. Optionally override `completions()`. The console owns the command; removal releases it after any active call returns. Metadata is copied at registration. WM's `TerminalDemo::CountCommand` demonstrates this alongside callback commands.

`args.get<int>(0)` and `args.get<double>(0)` return an expected value or `ArgumentError::Missing` / `Invalid`. `args.get<int>(0, 1)` defaults only when missing. Numeric conversion consumes the entire argument, rejects overflow and nonfinite floats, and follows `std::from_chars` syntax: decimal integers, dot-decimal floats, no leading `+` or whitespace. Use `if (!value)` to check errors, then `*value`. Raw indexing and iteration still provide strings.

`help` and `clear` are built in. Registration returns false for duplicate/reserved names or missing callbacks. Arguments support single/double quotes, empty strings and escaped quotes/backslashes; other backslashes remain literal. Argument views last only through the callback. Capture app state with a lifetime at least as long as the registered command; use `remove_command` when retiring it. Output and history default to 200 and 100 entries, configurable in the constructor.

Set `console.execution = terminal::Execution::Queued` to defer panel submissions. `enqueue(line)` also queues directly, returning false for blank input or a printed parse error. Input is echoed and saved to history on submission; owned arguments wait for `drain()`, which runs the current batch in order and prints results. Commands are looked up at drain time, so removed commands report an error. `help` and `clear` follow the same queue order. Recursive drains do nothing; commands enqueued by callbacks wait for the next drain. `pending_count()` reports waiting commands. `execute()` always runs immediately.

Use the owning thread and keep the console alive throughout a drain. Choose a drain point safe for your callbacks: WM drains before constructing its terminal UI because its commands only change local screen state; world-changing commands should drain after ECS execution returns. No background thread is created.

Set `Command::usage` to syntax such as `save [path]`; callbacks still validate arguments. Optional `Command::unavailable_reason` returns `std::optional<std::string>`: no value allows execution; a reason blocks it. Structs override `usage()` and `unavailable_reason() const`. The panel and `help <command>` show both. Unavailable suggestions remain selectable; Enter/Run report the reason. Empty reasons display "Command unavailable".

Keep availability checks cheap and read-only: visible hints refresh each frame, and `execute()` / each queued command in `drain()` recheck before running. Custom UIs can call `command_usage(name)` and `command_unavailable_reason(name)`. WM demonstrates this with `reset`, available after `count` changes the counter.

Call `terminal::panel(ctx, mk(parent), console, config)` during UI construction. Suggestions appear above the input while typing. Up/Down select; Tab, Enter, or clicking accepts without executing and immediately shows choices for the next argument. Set `console.enter_accepts_first_suggestion = false` so Enter submits the typed command unless Up/Down explicitly selected a suggestion. Editing or accepting a completion resets that selection. Tab and clicking still accept suggestions. The default is `true`; Enter runs when no suggestions are open. Escape dismisses suggestions first, then blurs. Up/Down recall history when the list is closed; Shift+Tab navigates. Command names, `help` targets, and registered argument choices complete, including unfinished quotes. Supply an ordinary `ComponentConfig` for dimensions, font and background. Use the optional overlay below for focus and input-layer management. For use without a renderer, include only `src/plugins/terminal/console.h`.

For live choices, set `Command::complete` or override `CommandBase::complete(const CompletionRequest&) const`. Return candidate argument values; the console filters by prefix, sorts, deduplicates, and quotes only empty values or values containing whitespace, quotes, or backslashes. Static `completions` remain a first-argument shortcut; a callback takes precedence.

`CompletionRequest` provides the zero-based `argument_index`, decoded `prefix`, original `line`, and parsed `arguments` excluding the command name. Arguments include the partial value when present; after a separating space, the new argument is absent. Views last only through the callback. Completion currently targets the final argument. Providers run when input changes, the command registry changes, or completion is explicitly requested. Call `console.invalidate_completions()` when app data changes to refresh an unchanged input; nothing is polled every frame. WM's `palette add amber` demonstrates live choices, and `palette remove <color>` demonstrates a later argument depending on earlier input.

Pass an optional fifth `AutocompleteStyle` argument to style one terminal. Its `list`, `row`, `selected_row`, and `description` fields accept ordinary `ComponentConfig` overrides. Selection overrides apply after row overrides. Defaults use flat rows with command/help columns and the current theme; no global theme changes are needed.

For a toggleable terminal, construct `terminal::Overlay controls(mapping, terminal_layer)` using your `ProvidesLayeredInputMapping<Layer>` and register `layered_input<Layer>` plus the modal plugin. The terminal layer should contain UI/text-editing actions and your toggle action, with gameplay actions omitted. Call `controls.toggle()` from your app-chosen action, then `terminal::overlay(ctx, mk(parent), console, controls)` every frame, including while closed. `open()`, `close()`, and `is_open()` also support buttons or code. `OverlayStyle` exposes `window` (modal configuration), `panel`, and `autocomplete` styling. A panel debug name prefixes its child names, allowing multiple terminals to be targeted separately.

Opening focuses the input and blocks background UI. Escape dismisses suggestions first, then closes and restores focus. Closing restores the previous input layer unless the app has already switched to another layer. Layer transitions clear collected actions; handle toggling before gameplay consumers run. Raw keyboard polling bypasses input layers and remains the app's responsibility. The mapping must outlive the controls; destruction restores its layer. WM uses F2 and an Open overlay button; Space increments a jump counter outside the overlay and only types spaces inside it.

## Command picker

Include `src/plugins/command_picker/command_picker.h`. Own a `command_picker::Picker` with entries `{command_line, label, category, shortcut_label}` and call `command_picker::panel(ctx, mk(parent), console, picker, config, style)`. Entries reference commands in an existing `terminal::Console`; command lines can include preset arguments. No terminal panel is required. Shortcut labels are display metadata; applications bind their own shortcuts.

Search matches command lines, labels and categories using case-insensitive ASCII subsequences. Up/Down select, Enter or clicking executes, and Escape clears search. The virtual list reveals keyboard selection. Unavailable commands remain discoverable and show their reason. Execution respects `console.execution`; queued results remain in `console.output()` after the app calls `drain()`. The panel returns true when execution succeeds or is queued. It preserves the terminal input draft.

`picker.query`, `set_entries()`, and `result` support app control. `Style` provides search, row, selected-row and detail overrides. For custom rendering, include only `picker.h` and use `refresh()`, `count()`, `entry()`, `select()` / `move()` and `activate(console)`. WM's `command_picker` screen demonstrates counter, color, grid and zoom commands.

Apps without a console use `command_picker::Palette` and `palette_overlay(ctx, mk(parent), palette, open, config)` from the same header. Items are `{id, label, category, shortcut, description, preview, on_activate, enabled}` — designated initializers read better than that list does — and ranking still comes from `Picker`, so the overlay and the panel can't disagree about what matched. Call it every frame, open or not, and flip `open` from your own shortcut.

```cpp
command_picker::Palette palette{{
    {.id = "save", .label = "Save", .category = "File", .shortcut = "Ctrl+S",
     .description = "Write the document", .preview = "Writes it back to...",
     .on_activate = [&] { save(); }},
}};
command_picker::palette_overlay(ctx, mk(root), palette, palette_open);
```

Matches gather under one header per category, with each category placed where its best match ranked and the commands inside it keeping their ranked order. Up and Down walk what's on screen, crossing headers and disabled rows and wrapping at both ends; Enter or a click closes the palette and then runs the callback, while Escape, a press outside and focus leaving all close without running anything. Every close restores the focus the palette found. Disabled commands stay visible but can't be selected, an item with no callback counts as disabled, and an empty query result says so in both panes.

The preview pane shows the selected command's `preview`, or its description when there's no preview. `PaletteConfig::render_preview` replaces that with your own drawing, `preview_fraction` sizes or hides the pane, and a narrow panel drops it on its own rather than squeezing the labels. The rest of the config covers the panel surface and size, the panel's `Style` overrides, header and preview overrides, the backdrop, and whether opening clears the query or activating closes. This isn't a modal: there's no singleton to install and no input gate, so pause the world yourself while `open` is true if that's what you want. Rebuild the table with `set_items()` before opening when enabled state or previews depend on live data.

## Timing charts

Include `src/plugins/charts.h` for backend-independent point bounds and nearest-sample lookup. Include `src/plugins/ui/line_chart.h` for `ui::imm::line_chart`.

Pass owned `ChartSeries` values (name, points, color), optional unit and selected sample index, and an ordinary `ComponentConfig`. The widget retains its data through the draw callback. Mouse hover selects the nearest X sample in each series. Applications can expose keyboard sample controls through `selected_index`.

The plot shares axes across series, displays bounds and a legend, handles empty and constant series, and leaves gaps at nonfinite samples. X values should be ordered for connected lines. Use short series names for the compact legend. The widget uses theme text/grid colors and explicit series colors. The minimum drawing area is 120 by 90 pixels.

`wm --screen=chart_lab` demonstrates empty, single, constant, negative, multiple and live series, plus keyboard-accessible sample controls. The first release covers timing line plots; bars, histograms, pie charts and broader chart interactions remain future work.

`LineChartOptions::label_font_size` sets the legend, axis and hover-label text size. It defaults to 12px. The plot reserves more space for larger labels.

For labels rather than numbers on x, include `src/plugins/ui/categorical_chart.h` and call `ui::imm::categorical_chart(ctx, mk(parent), data, options, config)`. The data is a `std::shared_ptr<const CategoricalChartData>` holding category `labels` and `series` of values aligned to those labels by index; build it where you parse or compute it, keep it beside whatever produced it, and hand over the same pointer each frame, because the draw callback holds that pointer rather than a copy. `CategoricalChartOptions::mark` picks grouped bars, the default, or lines. Bars stand side by side in series order inside each category's band and always keep zero on the axis. Lines after the first come dashed with a longer pattern each, points alternate circles and squares, and a series can override either with `dash` (`{0, 0}` is solid) or `point_mark`; a nonfinite value breaks the line and skips the bar.

The axis measures its labels in the font it'll draw them with, takes at most `max_axis_labels` candidates, and then drops the ones that wouldn't clear their neighbours, keeping both ends where they fit. Nothing is rotated or truncated, so the labels you get are the labels you gave it. Empty data draws `empty_text`, a single category sits in the middle, and series shorter or longer than the label list are treated as gaps or clipped. A transparent series colour picks from a built-in palette. If you want the geometry without the widget, `charts::bar_slot`, `charts::category_fraction`, `charts::finish_value_domain` and `charts::place_axis_labels` are pure functions in `src/plugins/charts.h`.

## File watching

Include `src/plugins/file_watcher.h` and compile `file_watcher.cpp`. Other platforms expose the same API and return `Unsupported` from `start`.

Own a `Watcher`, call `start` with existing roots, and check the `Started`, `Unsupported` or `Error` result. Starting again stops the previous watch first. Use `drain` on the app thread to receive owned paths and rescan hints. Events are notifications to inspect current state, not a complete filesystem journal. Native coalescing can combine changes. Rename may report old and new paths.

The macOS backend uses kqueue vnode events on a private thread (it used to use FSEvents, whose delivery depends on fseventsd and can be delayed or dropped when that daemon is unhealthy). It never calls application code from that thread. The event buffer is bounded; overflow produces one event with an empty path and `must_rescan = true`, meaning rescan all watched roots. Choose the limit through `Options`; `latency_seconds` is accepted for compatibility but no longer changes macOS delivery.

Call start, stop and destruction from the owning app thread. `stop` waits for in-flight native callbacks and clears pending events; destruction calls stop. No callbacks can retain the watcher after stop. Filtering, debounce, Git state and refresh policy remain application-owned.

## Related save files

`files::write_string_atomic` protects one file. When several files only make sense together, such as a submitted sheet and the progress file that counts it, `files::write_file_group` commits them as a unit and `files::recover_file_group` finishes a group that died partway. Prefer one blob when the files can honestly become one, since a single atomic write needs no journal at all.

Give each save slot its own journal path, then pass whole contents for every member:

```cpp
const auto journal = save_dir / "slot1.afh-journal";
bool saved = files::write_file_group(
    journal, {{save_dir / "sheet.png", sheet_content},
              {save_dir / "progress.json", progress_json}});
```

The writer first commits a journal holding every member's full contents, closed by a commit marker and checksum, and it won't touch a member until that journal is durable. Then it replaces members one at a time and retires the journal. Whole files make replay idempotent, so recovering twice can't count a submission twice. Members are writes only, and the journal holds a copy of each one until the group finishes.

Call `recover_file_group(journal)` before loading, and load only on `Clean` or `Recovered`. `Corrupt` and `Unsupported` mean the journal couldn't be trusted, so recovery touched nothing and preserved it. `Failed` means a valid journal couldn't finish yet, and the files on disk may still be a mixture. A false return from `write_file_group` needs the same care, because a failure after the commit leaves the journal for recovery rather than rolling anything back. The next group replays a pending journal first, while a damaged one makes the write refuse instead of overwriting evidence.

Calls serialize within a process, but there's no cross-process lock, so one process should own a journal at a time and groups shouldn't share members. The web promise is weaker. Nothing mounts persistent storage, the default save directories live in memory, and a host that mounts its own persistent filesystem still owns when it syncs. Groups recover within a session there; across reloads there's no atomicity to claim.

## Input binding persistence

Include `src/plugins/input_binding_codec.h`. `encode` and `decode` handle one binding; `encode_bindings` and `decode_bindings` handle an ordered binding list. Decoding returns `std::nullopt` for malformed data, unsupported versions/tags, unknown key/button/axis codes, invalid modifiers or invalid directions.

The format uses versioned strings, suitable for a JSON array or another application-owned container. For example, `v1:key:65:3:1` records A with Shift+Ctrl and explicit modifiers. `v1:key:65:0:0` is a permissive A binding; `v1:key:65:0:1` requires no modifiers. All four current binding alternatives are supported. Numeric codes follow the shared afterhours key/gamepad codes.

Decoding builds a separate complete list. Apply it to the active mapping only after successful decoding, so invalid input does not partially replace live bindings. Action names, layers, filenames, file containers and migrations from old application-specific formats remain caller-owned. This header adds no JSON dependency and is independent of binding display.

`v1` identifies the library's binding wire format, independently of the app's settings schema version. It is not configurable: a decoder version must agree with the bytes it accepts. Apps may keep their own schema version around these strings or serialize the public `AnyInput` alternatives using a different codec. Using afterhours input does not require using this persistence format.

## Input overlays

A temporary mode doesn't have to replace the active input layer. Call `open_overlay(layer)` on `ProvidesLayeredInputMapping<Layer>` and the overlay borrows every physical control that layer binds, while the active layer keeps the rest, so a held drawing mode can take the right stick and the interact button and walking on the left stick carries on underneath it. Borrowing ignores direction and modifiers, because a cursor bound to one direction of a stick shouldn't leave the opposite direction turning the camera. Only individual bindings disappear, so an alternate the overlay didn't borrow still works, and an action that exists in both layers collects once. There's one overlay at a time; opening another replaces it, opening a layer with no mapping returns false, and `close_overlay()`, `is_overlay_open()` and `get_overlay_layer()` cover the rest. Changes take effect at the next collection, the same as `set_active_layer`.

Controls held across a change don't change hands. The layered system reports the held actions it cut in `InputCollector::inputs_cancelled` for one frame, with `input::is_cancelled(action)` beside `is_held` and `is_pressed`, and it suppresses those controls until the player lets go. Check cancellation before treating a missing held action as released: a stroke ended by closing the overlay otherwise looks exactly like letting go, so it would commit a mark, and the still-held button would land as an interaction underneath. A release between frames isn't a cancellation, and neither is an action that an unborrowed alternate kept alive.

A gamepad disconnect and a window focus loss cancel held input the same way, with or without an overlay open, and neither closes the overlay. A disconnected pad's controls stay suppressed until it returns and can be seen letting go, since it reads as released while it's gone. The system collects nothing while a window that once had focus doesn't, and anything still held when focus returns needs a fresh press, which covers keys a backend never saw released. Headless and E2E runs never report focus, so they poll as they always have. Mouse motion is the one exception throughout, because each frame's delta is new input rather than a held level: an overlay consumes it while open and doesn't latch it afterwards. A plain layer switch also keeps its old meaning, including a held key carrying across it.

`effective_bindings(action)` returns what an action collects from right now, and prompts read it. `get_bindings(action)` still means the active layer alone.

## Input prompts

Include `src/plugins/input_prompts.h`. Device activity belongs to the normal `InputCollector`: both the standard and layered collection systems update it while checking bindings, before alternatives are reduced to one action. Prompts read `collector.device_activity.preferred()`; they do not poll inputs or maintain a second input history. Activity uses the same deadzone-filtered axis samples as gameplay. Axis identity is the physical axis and controller, so two bindings for one action cannot hide a held axis from device tracking.

Mapped key/button presses, new stick excursions and mouse clicks select the device. Incidental mouse motion and a held stick do not repeatedly switch prompts. Keyboard or mouse clicks win simultaneous activity. Unmapped keyboard or controller inputs do not affect prompts.

Pass `prompt_for(mapping, action, collector, preference)` to read the effective bindings, which include an open overlay and exclude the controls it borrowed. `DevicePreference::pinned` optionally overrides presentation; reset it to resume automatic selection. It never disables device input. An unbound device returns `std::nullopt`. The result retains the typed binding for artwork or glyphs.

English text is the default. `format_binding(binding, key_name)` accepts an app-owned key-name lookup, for example to show Return instead of Enter. `prompt_for` accepts an optional `BindingFormatter` for the entire binding. Use this for localization so modifier names, ordering and separators can follow the locale. The library does not impose a translation catalog or global mutable label map. Default gamepad labels describe button positions without assuming a controller brand. Persistence remains in a separate optional header.

## Native dialogs

Include `src/plugins/native_dialogs.h`. Compile `native_dialogs_macos.mm` and link Cocoa on macOS; compile `native_dialogs.cpp` elsewhere. The public types and calls are identical. Other platforms currently return `Unsupported`.

Own a `native_dialogs::Queue` on the main thread. Submit a `Request` with `Kind::OpenFile`, `Kind::SaveFile` or `Kind::Directory`. Requests own their title, initial directory, default filename and extension filters.

Call `process_pending()` from the application loop after ECS execution has returned, never inside a system, query iteration or widget callback. Submission does not open a dialog. Processing may enter the native modal event loop; recursive processing is ignored, and results stay unavailable until processing returns. Work submitted during processing waits for the next drain.

Retrieve a result once with `take_result(id)`. Its alternatives are `Selected` with an owned path, `Cancelled`, `Unsupported`, and `Error` with a message. Cancellation does not modify application state. Selected paths are not read or written by the plugin. Keep the queue alive throughout processing.

For tests, include `src/plugins/e2e_testing/native_dialog_responses.h`, create `testing::NativeDialogResponses`, push results, and construct the queue with `std::ref(responses)`. The responses object must outlive the queue. Each request consumes one response; exhaustion reports an error without opening an OS dialog. Tests can run with this provider on any platform.

## Render capture formats

Use `capture_render_texture_rgba` for owned RGBA8 pixels and physical pixel dimensions. Rows run from top to bottom; each row contains width times four bytes in red, green, blue, alpha order, without padding. Values are the stored render-target channels. The operation does not change their alpha convention.

Use `capture_render_texture_png` for owned encoded PNG bytes. Both return `std::optional` and report failure with `std::nullopt`. The backend with no graphics support returns failure. Invalid or unloaded targets fail rather than returning an empty successful image.

The older `capture_render_texture_to_memory` now consistently returns encoded PNG on both raylib and Metal, or an empty buffer on failure. Metal callers that previously indexed its raw bytes must move to `capture_render_texture_rgba`. The library's Metal tests have been migrated. The reviewed external caller in endless-dance-chaos supplies PNG screenshots to MCP and retains that behavior.

Backend tests capture the same nonsquare target with a translucent red top and opaque blue bottom. They verify dimensions, channel order, orientation, alpha, legacy PNG signatures, byte-for-byte PNG decode versus RGBA, and failed readback. No CPU image editing or mutable texture upload API is added here.

## E2E key chords

`key Cmd+A` holds the actual Super modifier (Command on macOS, Windows/Super elsewhere). `Cmd`, `Super`, `Win` and `Meta` are case-insensitive aliases; `Ctrl` remains Control and `Option` means Alt. Combine modifiers with `+`. Scripts that intended Control must use `Ctrl+`, not `Cmd+`.

The action key emits one delayed press; modifiers are held without press events. The handler releases the chord after two frames. Reset, skip and timeout clear injected input.

With `AFTER_HOURS_ENABLE_E2E_TESTING` defined, `graphics::is_key_pressed`, `is_key_pressed_repeat`, `is_key_down` and `is_key_released` read injected keys on every backend, the same as the input plugin. A released injected key reports `is_key_released` one frame after its press.

## E2E gamepads

`gamepad_connect PAD` plugs in virtual gamepad PAD (0-7) and `gamepad_disconnect PAD` unplugs it. While connected, every read of that pad id comes from the script, not hardware, on raylib and sokol. The input plugin stops at the first unconnected id, so connect pads in order from 0.

`gamepad_button PAD BUTTON` taps a button: one delayed press, held for two frames. `gamepad_down PAD BUTTON` holds it until `gamepad_up PAD BUTTON`. `gamepad_axis PAD AXIS VALUE` holds an axis at VALUE (-1 to 1) until the next `gamepad_axis` for it; set 0 to centre it. Buttons and axes use the `gamepad_buttons` / `gamepad_axes` names, case-insensitive: `gamepad_button 0 RIGHT_FACE_DOWN`, `gamepad_axis 0 LEFT_X 0.8`. A disconnected pad, unknown name or out-of-range value fails the command. Reset, skip and timeout disconnect every virtual pad.

## E2E arguments

Quote arguments containing spaces: `assert_ui header "text=My Project" hidden=false` or `assert_ui header text="My Project"`. Inside double quotes, `\"` means a literal quote and `\\` means a backslash. Other backslash sequences stay literal; `""` is an empty argument. Unclosed quotes fail the script with its line number.

Text commands such as `type`, `expect_text` and the value in `expect_input_text` still accept the unquoted rest of the line verbatim. To use escapes there, quote the entire text. Custom handlers receive decoded arguments and should not tokenize them again.

## E2E wall-clock waits

`wait SECONDS` and `wait_until SECONDS cmd ...` count the host's `dt`, so `--time-scale 4` makes them four times faster in real time and a slow headless tick makes them slower. That is right for anything the frame loop drives. A thread, subprocess or socket keeps real time instead, so use `wait_wall SECONDS` to pause the script for that long on `steady_clock`, or `wait_until_wall SECONDS cmd ...` to retry a check until a real-time deadline. Frames keep running during both. The per-script timeout pauses until the deadline, and `is_idle_waiting()` stays false, so the host renders every frame. An expired `wait_until_wall` fails the script with the last mismatch, e.g. `wait_until_wall 2s: worker still busy`. A custom handler that calls `retry()` inside one is not timed out after 30 frames.

## E2E running commands

Checks retry, but a command with side effects, such as walking somewhere while a key is held, needs to start once and then steer. `start_running(timeout_seconds, release)` gives it that lifecycle, so there's no command-name whitelist to join and nobody resets `frames_alive`:

```cpp
register_command(sm, "walk_to", [&](PendingE2ECommand &cmd) {
  if (cmd.start_running(10.f, [] { input_injector::set_key_up(keys::W); }))
    input_injector::set_key_down(keys::W);   // first frame only
  steer_toward(cmd.arg(0));
  cmd.report_progress(std::format("{}m from {}", metres_left(), cmd.arg(0)));
  if (arrived()) cmd.consume();
});
```

The runner already holds dispatch while the command pends, and running replaces the 30-frame check timeout with the handler's budget of cleanup `dt`. A timeout of 0 leaves the script timeout as the only bound. The framework calls `release` exactly once. Completion, handler failure, the running timeout, and cancellation by script timeout, skip, or reset all go through it, so held input can't leak into the script that follows.

Timeouts quote the latest `report_progress()`, for example `Command 'walk_to' ('pond') timed out after 10s running (612 frames); 12m from pond`. A host can also read `runner.running_command()` for the name, line, progress, elapsed time, budget, and frame count.

`wait_until` still means "retry this check". Once a command has started running, `wait_until` won't rearm it, even if a script wrapped it in one, because rearming a side effect would start it a second time. The running budget and the handler's result win instead.

Two things stay with the handler. It has to supply the release callback, since only it knows which keys and steering state it took, and the budget counts `dt`, not wall time.

## E2E --time-scale on a fixed-step sim

`--time-scale N` runs N fixed ticks of `fixed_dt` per frame. It never scales dt.

Wire it up with `afterhours::testing` in `src/plugins/e2e_testing/harness.h`:

```cpp
graphics::RunConfig cfg;
cfg.fixed_dt = 1.f / 60.f;
apply_time_scale(cfg, args.time_scale);          // sim_steps *= substeps
run_fixed_steps(systems, entities, cfg, dt);    // step_count() fixed_ticks
```

`substeps_for_time_scale` rounds a fractional scale to a whole step, minimum 1. Without `fixed_dt`, `apply_time_scale` does nothing.

## Shader failures in tests

Raylib doesn't fail a shader load in any way a test can see. A program that won't link, or a `.fs` that got renamed, comes back as raylib's default program with a perfectly good id, so `shader.id != 0` calls it loaded and a screenshot still looks plausible while the water draws flat. The loaders now record those loads instead of letting them pass quietly.

`graphics::is_shader_valid(shader)` answers for the handle: it holds a live custom program, not an empty id and not raylib's default. `graphics::shader_failures()` answers for the run, and it's the stricter of the two, because a missing vertex file beside a good fragment shader links against raylib's default vertex stage and leaves a live program that still isn't the one you asked for. Each entry carries the shader's name, where its stages came from, what the backend did, and how many times it happened. Nothing about the return value changes, though. A load still hands back whatever the backend handed back, fallback and all, so a shipping game keeps drawing the way it draws today and only the test gets stricter.

Give memory shaders a name with `load_shader_from_memory_named("water", vs, fs)`, and file shaders with `load_shader_named` when the path won't identify them. Unnamed file loads keep their path. Effects, the lit and instancing shaders, and house_of_cards already load under their own names, including effect files the include expander couldn't even read. A game with its own loader can report through `graphics::record_shader_failure(...)` so its scripts see those too.

In a script, that's one line, and the builtin handlers register it for you:

```
expect_no_shader_failures
expect_no_shader_failures water
clear_shader_failures
```

Put the assertion after whatever loads the shaders. Startup loads count, since nothing clears the collector at a script boundary, and `clear_shader_failures` is there for a script that wants a fresh window on purpose. The named form also fails when nothing ever loaded that shader, because otherwise it would pass just as happily with the load deleted. The failure names every broken shader rather than timing out, because a recorded failure can't un-happen on a later frame. What it can't give you is the GLSL compiler's own error: raylib prints that through its trace log and offers no way to ask for it back, so the reason says "fallback" or "no shader" and points you at the log.

## Image tint

Use `ComponentConfig{}.with_image_tint({255, 120, 60, 200})` with `image`, `sprite`, `image_button`, or `with_texture`. RGB multiplies the source pixels; tint alpha multiplies the widget's opacity and ancestor opacity. Omitting the option restores white tint on a reused widget. Backgrounds and labels keep their own colors.

## Text visibility assertions

`expect_text "Label"` accepts a label whose bounds overlap the window and all ancestor clips by at least one pixel. `expect_text_fully_visible "Label"` requires its entire label bounds inside that area. Both use substring matching and work with immediate and batched rendering, including composed styled labels. These are bounds checks, not tests for glyph occlusion by another widget.

Use `assert_ui row_name text="Label"` to check the label's value even when it is clipped or hidden. Custom draw code using `register_text` asserts visibility itself; use `register_text_in_clip` when it has clipping bounds.

## Font tiers and zoom

`with_font_size(FontSize::Medium)` and `with_font("Inter", FontSize::Medium)` use the theme's tier size. Adaptive mode multiplies it by `ui_scale`; Proportional mode scales it from the 720px reference height. Component mode overrides screen mode, which overrides the app default. Explicit `pixels(...)` and `h720(...)` sizes retain their units. Config copies preserve both interpretations until measurement or rendering.

## Minimum touch targets

Set `enforce_min_touch_target = true` in `UIStylingDefaults::get().get_validation_config_mut()`, with `mode = ValidationMode::Warn`. `min_touch_target_size` defaults to 44 UI pixels on each axis, measured after layout and zoom. `highlight_violations` enables outlines.

The check uses click/drag listener bounds after transforms, scrolling, ancestor clipping and window clipping. Hidden, disabled, pointer-ignored and fully clipped controls are excluded. Partially clipped controls use their remaining clickable area. Register validation updates after UI layout and the overlay after UI rendering, before ending the frame. Both collection modes are supported.

## Text storage

`src/plugins/ui/text_input/storage.h` holds the `TextStorage` concept, `StringStorage`, and `GapBufferStorage` for a document you own and read in pieces:

```cpp
afterhours::text_input::HasTextInputStateT<GapBufferStorage> field{initial, 0};
field.storage.for_each_chunk([&](std::string_view run) { draw(run); });
std::string line = field.storage.substr(start, length);  // copies just that
```

Storage no longer promises a `std::string`. Readers take chunks (one or two contiguous runs, no copy), a `substr`, or `flattened()`, a contiguous view materialised once per mutation and invalidated by the next one. `text()` still returns a whole-document copy when you really want one. Editing ops read the flattened view, so the string-backed common path stopped copying the field on every keystroke rather than getting slower. On a 200 KB document, 20,000 inserts at the caret took 43 ms in a string and 0.2 ms in the gap buffer; flattening after each of 2,000 edits cost 13 ms against 112 ms for insert-plus-copy.

Two limits are worth knowing. The imm widgets bind a `std::string &` and flatten every frame, so a gap buffer doesn't speed up `text_area`, and undo still snapshots whole strings. A custom storage backend needs `flattened`, `substr`, `at` and `for_each_chunk` to keep satisfying the concept.

## One text field, either shape

`HasTextInputState` and `HasTextAreaState` are the same component, and `text_field()` draws it in whichever shape the config says:

```cpp
text_field(ctx, mk(parent), draft,
           ComponentConfig{}
               .with_size(ComponentSize{percent(1.f), pixels(36)})
               .with_multiline(grown)
               .with_auto_grow()
               .with_max_lines(5)
               .with_submit_on_enter());
```

Use `text_field` rather than branching between `text_input()` and `text_area()` when a field can change shape. An imm entity's identity is its call site, so the branch is two fields however unified the state underneath is; one call site keeps the text, caret, selection, undo, focus and submit listener, line breaks included. The length cap follows the shape (256 bytes on one row, unlimited on several) unless you set your own, paste maps breaks to spaces only while the field is one row, and Escape in a text area still belongs to whatever encloses it. A state you build by hand and never draw starts single-line: `set_multiline(true)` if it is a document.

## Checkbox marks

`ui::imm::checkbox` draws a font-independent checkmark when checked and leaves the unchecked indicator empty. Marks use the existing text color, alignment and inset settings, scale with the control, and respect disabled styling and opacity. `with_checkbox_indicators("yes", "no")` supplies custom text; `("", "")` hides both indicators. The supplied boolean is authoritative on every call; pending clicks toggle that value. External changes update the mark without reporting user input. See WM’s `checkboxes` screen.

Uniform UI borders draw inside the component bounds at their configured width, with widths resolved for the component’s scaling mode. Rounded and mixed corners preserve the outer radius; oversized widths fill the available interior. Focus rings use separate outward outlines.

## Tab navigation

`with_skip_tabbing(true)` excludes a control from keyboard traversal without changing pointer input. Passing false or omitting it on a later frame restores traversal. A manually added `SkipWhenTabbing` tag remains independent and must be removed by its owner. Config state is available as `UIComponent::skip_when_tabbing`.

## Imm panels in the world pass

A canvas that draws its nodes in z order can't use ordinary imm controls, because the screen pass runs after the whole world and every control floats on top. Anchor the panel instead, then queue it beside the game's own draws:

```cpp
ui::WorldCamera camera{{400, 300}, target, zoom};
auto node = imm::div(ctx, mk(root, 0),
    ComponentConfig{}
        .with_size({pixels(300), pixels(200)})
        .with_absolute_position(node.x, node.y)
        .with_world_anchor(camera, node.z));
imm::button(ctx, mk(node.ent(), 0), /* ordinary config, world units */);
ctx.add_world_occluder(camera, front.z, front.rect);

// In the world pass, before the screen renderer:
ui::WorldQueue<Action> queue(camera);
queue.draw(back.z, [&] { draw_node(back); });
queue.panel(node.ent());
queue.draw(front.z, [&] { draw_node(front); });
queue.flush(ctx, fonts);
```

Position and size are world units. The screen renderers skip the subtree, the queue paints it at its z through the immediate renderer, and hit testing maps the pointer through the same camera, so buttons, slider drags, scrollbar drags, and selectable text stay under the cursor at any zoom. Screen chrome takes the pointer first. Declare an occluder for each node the game drew itself, or a covered control will still take clicks; panels cover lower panels on their own.

The camera pans and zooms, and deliberately doesn't turn, since a scissor can't follow a turned camera. Text rides the zoom with no readable floor and no placeholder, which is the game's policy to make. Dropdowns, tooltips, menus, text inputs, and drag groups still read the screen pointer or open in screen space, so keep those out of world panels for now.

## Level scopes

Include `src/core/level_scope.h` to switch levels inside one state. A `LevelScope` represents one load, owns its cleanup callbacks, and tracks every collection that holds the world. Entities those collections create while the scope is active belong to the load, including gameplay spawns, while permanent entities stay app-owned.

```cpp
LevelScope park{"park", world, ui};
park.activate();
load_park(); // registers callbacks where each cache is built
park.on_release_resources([] { unload_terrain_gpu(); });
park.on_clear_references([] { collidable_grid::reset(); });
// At a frame boundary, when the player leaves:
park.unload();
```

Cleanup merges pending entities, releases resources while the level still exists, clears borrowed references, and then destroys the load's entities with their component destructors. Callbacks run newest first inside a phase and never fire twice, so loading Park again as a fresh scope is safe. `cancel()` does the same work for a partial load and restores the level underneath. The name-only constructor tracks the default collection when a game has just one. `app_states`, `shutdown()`, and `reset_for_new_session()` keep their existing behavior, and deleting everything clears the scope stack so nothing stamps the next session.

## Closed captions

Include `src/plugins/closed_captions.h` and call `closed_captions::attach()` once. Every sound registered with `set_caption(name, "[birdsong]", seconds, priority)` then captions itself when it plays, and `closed_captions::draw(width, height)` puts the stack over a finished frame. Sounds a game plays itself go through `queue().push(channel, text, position, seconds, priority)`.

Repeats on one channel merge into `[birdsong] x3`, a different sound on that channel replaces the line, and durations clamp to a readable minimum and a maximum that merging can't bank past. A full queue drops ambience before it drops anything that matters, and positional plays get a chevron from the same left/right value sound_system pans with. Mirror your captions setting into `queue().enabled`, and hand in your game clock with `set_clock` if captions shouldn't age through a pause. `expect_caption [birdsong]` joins the audio E2E commands and retries until the caption is live.
## Styled markup and submenus

`ui::parse_styled_text("[COLOR:Gold]+5[/COLOR] [BOLD]now[/BOLD]", white, resolve)` (`src/plugins/ui/styled_text.h`) turns markup into the `TextSpan` runs `with_styled_label` already takes. The game supplies the color-name resolver, colors nest, unknown brackets like `[E]` stay visible, `[[` escapes, and `[ITALIC]` is dropped until spans grow an italic face. `strip_styled_markup` gives the plain text for measurement.

`ui::overlay::place_submenu(parent, row_y, w, h, screen_w, screen_h)` differs from `place(Right)` on purpose: it overlaps the parent so the pointer doesn't fall through a gap, keeps an edge inset, and stays on its preferred side when neither side fits. Pass the side the parent level used as `preferred`, or a deep chain that flipped left will zigzag back over the top menu.

Menus use that placement themselves. A `MenuItem` with `children` (or `MenuItem::submenu("Export", {...})`) opens a submenu beside its row, as deep as the tree goes, and every level keeps the marks, shortcuts, scrolling and tray arrow keys of the top one. Hovering a parent opens it, with a short grace before a crossing row closes or switches it; clicking a parent or pressing Enter moves in, the right and left arrows go deeper and shallower, Escape peels one level, and a press outside every panel closes the menu. Call `context_menu_selection`, `dropdown_menu_selection` or `menu_list_selection` to get the chosen leaf back as a `MenuSelection` path of one index per level; the plain int entry points still report flat choices and refuse to name a nested one.
## Prompt atlases

Include `src/plugins/prompt_atlas.h` when a prompt should be art instead of a text keycap. An `Atlas` over a sheet you loaded takes regions by key code, button code, or icon name, which is the shape a manifest loader already has. Resolution always returns text too, so a missing region is a keycap rather than a hole.

```cpp
prompt_atlas::Atlas atlas(sheet);
atlas.add_name("keyboard_w", {0, 0, 64, 64});
auto resolved = atlas.binding(binding); // sprite, or nullopt, plus text
prompt_bar(ctx, mk(parent), {prompt_item(resolved, "Move")});
```

Code entries win over name entries, and name lookups go through `input::icon_for_key` and `icon_for_button` on raylib. The library doesn't invent controller family names here; register the names your art uses and ask `atlas.name("playstation_cross", "Cross")` for them. A chord with modifiers, a stick, and a mouse axis stay text on purpose, because drawing "S" for Ctrl+S advertises a control that doesn't do the thing. `atlas.prompt(...)` takes the `input_prompts::Prompt` you already have and keeps its label, including a localized one.

Games without art can call `prompt_atlas::generate()` after graphics init. It draws every key in `key_codes.h` plus buttons 1..17 into a render target and owns the uploaded texture, so there's no image to ship and no licence to track. Sokol has no bundled default face, so load a font first or pass `Style::font`; generation refuses when it can't measure text instead of returning blank keycaps. The pad art is positional, a highlighted d-pad arm or face position, and doesn't claim to know which controller the player holds. On the none backend the resolver and fallbacks work and generation refuses.
## World anchors

Include `src/plugins/world_anchor.h`. A game hands in what its level already knows — `terrain_height`, `water_height`, optionally `terrain_normal` and `canopy_points` — and `anchor(surfaces, kind, position, options)` turns authored x/z into a placement. Kinds are the level-data spellings (`anchor_from_string` parses them): `terrain`, `terrain_min_footprint`, `water_surface`, `water_bed` and `nearest_canopy`. The minimum-footprint anchor buries a foundation to its lowest corner rather than leaving one in the air, and a surface that isn't there answers nullopt, so a boat anchored away from water complains at load instead of parking inside a hill.

Options cover a turned footprint, `point_at` targeting (it turns the footprint too), an x/z snap applied before sampling, a world offset applied after, and normal alignment from upright to flush. `auto_steps(surfaces, door)` sizes even rises from the ground to a door sill, resampling the ground where the steps actually land; a low sill gets no geometry and a buried sill is an error. JSON parsing and what a door means in your game stay yours.
## Animated models

Include `src/plugins/animated_model.h` (raylib only). `AnimatedModel::load(path)` loads a skinned model and its clips together and fails when either is missing, so a static prop can't pose as a character. Play by name with `play("wave", {.loop = false, .crossfade = 0.25f})`, call `update(dt)`, and `draw(pos, yaw_deg, scale)` inside your own 3D pass. `HasAnimatedModel` plus `AnimatedModelUpdateSystem` keep the clocks moving for entities; drawing stays yours, because only the game knows when its 3D pass is open.

Raylib takes an integer frame and drops clip timing on load, so the header blends the frames around the current time itself and takes an fps at load (60 by default, what raylib's glTF loader resamples to). A crossfade is the same blend one level up, and the old clip keeps playing while it fades out. Skinning is CPU work in raylib, so each `AnimatedModel` owns its model: characters out of step with each other are separate loads, and instanced crowds aren't here yet.
## Colour-vision simulation and contrast

Include `src/plugins/accessibility_post.h` and own an `accessibility::PostProcess`. Render the frame into a render texture as usual, call `apply(frame)` after `end_texture_mode()`, then present it. Typical vision at contrast 1 allocates nothing, so leaving the call in the frame loop costs nothing until a setting turns it on.

accessibility::PostProcess post;
post.settings = {accessibility::Vision::Deuteranopia, 1.f};
// post.settings = accessibility::Settings::high_contrast();
post.apply(graphics::get_render_texture());

The matrices are Machado, Oliveira and Fernandes (2009) at severity 1.0, applied in linear sRGB; contrast comes last, on encoded values, and clamps to 0..3. Simulation is for checking whether colour coding survives. It isn't a correction, and it doesn't move colours apart for a player who can't tell them apart. `accessibility::transform_color(color, settings)` runs the same maths on one colour, which suits a settings preview that shouldn't need a frame.

Raylib loads the shipped `resources/shaders/accessibility.fs` through `effects::Effect`, so ship that file beside `blur.fs`. Sokol uses a Metal twin of the same shader and reads no file. The none, PSX, and Vulkan paths refuse with `@notimplemented` and leave the frame alone; `apply` returns false there, and also when a pass is still active on sokol.
## Accessibility on macOS

Include `src/plugins/ui/accessibility_bridge.h` and register `PublishAccessibilityBridge<InputAction>` as an update system after `ui::setup()` has registered its own. It publishes the semantics widgets already carry as a tree of elements, then puts that tree in front of AppKit as the accessibility children of the view the canvas is drawn in. A frame that's already yours can call `accessibility_bridge::publish(ctx)` and `apply()` instead, as long as it does so after the post-layout systems: layout, visibility, tab order and tray selection have to be final, and a press replayed before `HandleClicks` gets cleared by it.

Sokol on Metal needs nothing else, because its implementation unit compiles the adapter and names its own window. Raylib has no implementation unit, so a raylib app defines `AFTER_HOURS_ENABLE_MACOS_ACCESSIBILITY`, adds one `.mm` that includes `accessibility_bridge_macos.h`, and passes `raylib::GetWindowHandle()` to `apply()`. Everywhere else `publish()` still works and `apply()` is false, which is how a test asserts what a screen reader would get without a window.

A widget is one element however many entities it took. The bridge drops focus-cluster parts and the plain text inside a widget, keeps the real controls a widget contains (an open dropdown's options, an alert's dismiss button), and sends actions the other way, from the row that was pressed to the part that owns the click. Press, increment, decrement and focus queue and drain at the next publish, so they land on the build that reads them. Hidden and inert subtrees leave the tree, an input gate drops the page behind a modal without dropping the dialog, and a frame is the part of a widget that's actually on screen. An app that presents a fixed resolution into a differently shaped window passes a `FrameTransform` taken from `window_manager::content_viewport`.

The AppKit objects survive a rebuild. Identity comes from the entity handle, a sync diffs against what it last said, and scrolling moves frames without notifying anybody, while structure, values and focus each get the notification that belongs to them. Native subviews keep their own accessibility children, after the canvas's.

What isn't there yet: content scrolled out of a viewport isn't reachable until something scrolls it back, because there's no scroll area element or show action. Text fields report a name, a value and focus, not a caret, a selection or a range, and a text area reads as a text field. Segments and tabs don't say which one is selected beyond the group's value. One bridge serves one view.

# afterhours gaps

Friction hit while building on afterhours in other repos. The first four
collections, the verbatim copies of every project's gap file, and the
triage behind them live in wm_afterhours
(`~/p/wm_afterhours/docs/AFTERHOURS_GAPS.md` and
`docs/afterhours_gaps/COLLECTED.md` there). This file now carries what's
new since the fourth collection of 2026-12-14, checked against this repo
rather than restated on trust. The original November list stays at the
bottom as history, because most of it has shipped. Not commitments, just
the list.

## Collected from sibling projects, 2026-12-19 (fifth collection)

A very small round, and that's the finding rather than a shortcut.
Every project under `~/p/` was checked again: 43 gap-named markdown files,
including vendored copies and worktrees. Of the 24 files in the fourth
collection, 23 were byte-identical to their sources, and all 11 vendored
copies of this file matched this repo exactly, so nobody was carrying
downstream edits to the library's own list. Only two consumers have
committed anything since December 14. Cartographer rewrote the top of its
gap file on December 17 as a prioritized "what to move next" and retired
stale requests underneath it (869 to 891 lines), while wm_afterhours added
73 lines the same day from a reference pass, new-widget labs, and a mixer
form stress test. Everything below comes from those two diffs. Claims were
rechecked against `origin/main` `4f72c1ca`, which landed the night of the
fourth collection, after that round had already checked against
`5847393e`. Several items therefore react to plugins that are only days
old.

Three things run across both projects. Tests still can't see some
failures, because a fallback shader renders a plausible frame, a running
command looks like a retrying check, and a screenshot baseline can't
compare the same scene at two scales. The new compound widgets also don't
behave like widgets yet, since rating, segmented control, alert, and the
form rows each keep pieces of their size, focus, or font to themselves.
Finally, the December 14 plugins need a second mile. Nothing below asks
for them again, but Cartographer and WM both hit the edge where a working
core stops short of adoption.

Items 1 through 26 were implemented in this repo on 2026-12-19, each with
maintained tests; the changelog says what changed for someone bumping the
submodule. Items 27 and 28 remain consumer work. WM still has to decide what
its screens may register with the `SystemManager`, and Cartographer still has
to propagate its progress-write errors, connect its sound paths to existing
buses, route pinch to the active view, and test its saved, CLI, and frozen
look choices.

### Ranked: broad and internal first, local last

This ranking combines likely reach with how much easier the library's own
internals make the work. Reach comes from current source usage across
consumers, earlier collections, and how ordinary the job is, so a new widget
isn't treated as narrow merely because only WM has exercised it yet. E2E
scripts exist in 11 consumers, sliders and borders in 8 each, and sound and
shader loading in 7 each. Internal advantage matters as much as raw size: a
fix ranks high when the library already owns the renderer, runner, layout,
or entity collection and a game would otherwise fork or copy that machinery.
Pure data structures rank low even when they're easy, because a game can
write them just as well. Composite bullets are split where their halves
don't belong together, and the detailed evidence stays in the project
sections below.

1. **Finish batched rotation for borders, custom draws, and the slider
   pointer.** Rotation, borders, sliders, and custom draws all have broad
   use, and this is mostly plumbing that already exists. RenderImm rotates a
   whole widget, outline primitives already carry rotation fields, gradients
   show the push/pop pattern, and hit testing already resolves the world
   transform. A game can't repair the batched command buffer from outside.
2. **Fix the entity reset crash on a second headless resolution.** Screen and
   resolution resets sit under E2E and screenshot work in many consumers, and
   only the library owns slots, pools, and singleton lifetime. It isn't
   second because the diagnosis looks easy, though. Ownership between WM's
   two collections and the library is still unresolved, so severity and
   internal necessity carry it.
3. **Make settings and form rows fit the row they're given.** Settings screens
   are nearly universal, while fixed controls overflowing at small sizes will
   meet every adopter. Autolayout already knows how to shrink children,
   `SettingRowConfig` already has slot overrides, and the convenience
   functions simply don't expose or use that machinery well.
4. **Give E2E a real running-command contract.** Eleven consumers have E2E
   scripts, and multi-frame actions aren't a Cartographer peculiarity. The
   runner already holds dispatch, cleanup owns timeouts, and `retry_with`
   carries diagnostics, so the remaining work is an explicit running state
   with cancellation rather than a new runner.
5. **Make alert inherit its caller, wrap, and scale.** Alerts and callouts are
   ordinary game and app UI, but the current widget ignores the caller font,
   clips long text, and keeps pixel constants. `inherit_from`, text wrapping,
   reference-resolution sizes, and accessible names all exist beside it.
6. **Make rating and segmented control keyboard-visible, and clear the
   segmented label.** Segmented controls suit settings and apps, ratings are
   narrower, and both currently hide which child has focus. Trays already
   provide one Tab stop, arrow navigation, repeat, and a focus ring on the
   selected child. The main cost is settling D38's selection semantics, not
   building navigation. Clearing `config.label` shouldn't wait for that.
7. **Make shader fallback observable to tests.** Seven consumers load shaders,
   and a plausible fallback frame can make any visual suite lie. Backends know
   whether a shader id is valid, effects code already checks it, and the E2E
   runner can own a per-run collector. Reporting raylib's exact compile reason
   is harder, so validity, name, and assertion should land first.
8. **Stop `form::integer` enumerating and overflowing its range.** Numeric
   settings are common, and undefined behaviour in a public helper shouldn't
   wait for someone to choose wide bounds. Rejecting unsupported spans is
   trivial, although a proper numeric stepper takes more work because the
   current row expects string options.
9. **Compare screenshots at a logical size, and compare regions.** Visual
   tests are widespread even though only Cartographer and WM use this exact
   baseline path today. The tolerant diff exists, and `image.h` already has
   resize and crop, so the library mainly needs an opt-in contract that
   refuses aspect changes and doesn't rewrite references.
10. **Let an input overlay borrow particular controls.** Maps, inventories,
    drawing modes, and pause-adjacent tools make this a common gameplay shape,
    and four consumers already use layered input. The collector rebuilds every
    frame and can already find actions using a binding, but held-state cleanup
    on cancellation, disconnect, and focus loss makes it a real design job.
11. **Give spatial sound a moving voice handle.** Any 3D or large 2D game can
    use this, and the library owns the listener, pools, buses, fades, and
    per-frame fade tick. It isn't higher because sounds are still name-keyed,
    `play_at` doesn't choose an alias, actual playback is raylib-only, and the
    pan sign and attenuation curve need backend checks before adoption.
12. **Order cleanup for a level switch inside one state.** Level-based games
    all face GPU caches, borrowed references, and entities in some order.
    The stale `gap/r206-level-scope` branch is a starting point, but it cleans
    entities before caches, covers only the default collection, and sits far
    behind main, so the useful phases still need designing.
13. **Recover related save writes as a unit.** Save integrity matters broadly,
    and the library already has the temp-file, fsync, rename, and directory
    sync internals. The protocol is the hard part, though. Commit markers,
    replay, web storage, and kill-between-writes tests are a transaction
    system, while many games should honestly consolidate into one blob.
14. **Timestamp play records and let the library silence headless audio.**
    Seven consumers use `sound_system`, and test recording already captures
    most of the record. A timestamp is small; an audio switch needs care
    because backend initialization happens in different places.
15. **Make gradients respect corners and hover, then consider more stops.**
    UI-heavy games will use gradients, and hover tinting is easy in the
    renderers. Rounded fills are not, because each backend's rounded
    tessellation needs per-vertex colour rather than one flat colour. Games
    can band rectangles today, which lowers the urgency without removing the
    value.
16. **Give the spatial grid an exact radius query or an honest candidate
    contract.** This is almost trivial, since the grid already collects the
    bounding square and can filter stored bounds. It ranks here because
    callers can filter candidates themselves. Only WM's lab touches the grid
    today, since Cartographer dropped its write-only migration after the
    December 17 check.
17. **Fill the small December plugin holes.** `AssetPack` keys, look-decision
    serialization and unregister, and a `seed_for` that can express no seed
    are each small because the registries and index are right there. They're
    also narrow until more games adopt those plugins, and games can serialize
    look decisions from `all()` in the meantime.
18. **Add rating hover preview, read-only mode, and star colour.** These are
    small and belong in the widget, since hover and focus state already live
    in the UI context. Rating itself is simply narrower than settings,
    alerts, or segmented controls, and a game that needs a bespoke one can
    draw stars in a custom draw without fighting the library.
19. **Move ambient loops onto voice handles, with game-chosen sample policy.**
    Rivers, waterfalls, torches, and towns are a real pattern in exploration
    games, but this depends on item 11 and doesn't have its reach. The library
    should offer a point or callback, while strongest-sample versus nearest
    sample remains sound design that Cartographer is better placed to choose.
20. **Add blurred, squeezed, gradient, and chromatic text.** Display type
    matters in plenty of game menus, yet there's no shared text-effect path to
    extend. Raylib and fontstash draw text differently, measurement has to
    agree with the result, and both UI renderers need the same semantics. A
    game can also get its exact look today with a custom draw or shader, often
    more cheaply than the library can generalize it.
21. **Reproduce the large-type overflow indicator before changing it.** This
    might be a broad measurement defect, or the indicator might be right about
    a box copied from a CSS line height. Until a minimal case separates those,
    it shouldn't outrank known work, and WM can size its display boxes itself.
22. **Extract an indexed surface grid.** Bounds, cell lookup, and palette
    indexing are clean and testable, but they're also ordinary game code with
    no renderer, entity, or backend advantage. Cartographer should keep it
    until another game wants the same half-open, empty-on-missing contract.
23. **Share an asset-pack reader interface, not Cartographer's format.**
    Compression, CRC checks, directory listings, raylib callbacks, loose
    fallback, and remount policy describe one shipping game. The library's
    `APAK` reader proves little about that format, although item 17's key
    listing and better range validation are still worth doing on their own.
24. **Allow several lines on one widget.** A cross taking two widgets is mildly
    annoying, and the renderer could carry a small vector. It's also a cheap,
    clear workaround with no correctness cost, so it shouldn't displace
    anything a game can't do itself.
25. **Blend or filter distant birds without restarting the phrase.** This is
    Cartographer's sound design, down to which calls come from a real bird and
    which come from a virtual tree. Backend filters aren't uniform either.
    Voice handles from item 11 would give the game the right seam, and the game
    should keep the policy above it.
26. **Extract direction-fan local steering.** Cartographer has two fans, while
    terrain, herd behaviour, and return-to-home rules make the useful part
    hard to separate from the game. The unmerged terrain-steering branch
    doesn't settle this contract. Wait for a second game, as Cartographer
    itself suggested.
27. **Give WM screens a host hook for commands and lambda systems.** This is
    WM's architecture, not an engine gap. `CommandRegistry` and lambda systems
    already work when a host registers them, and Cartographer has adopted the
    registry. WM should decide what its screens may register and when.
28. **Do the consumer-side adoption chores.** Cartographer should propagate
    `write_progress` errors, connect its sound paths to existing buses, route
    pinch to the active view, use the deterministic clock's public calls while
    keeping its seed mixer, and test saved, CLI, and frozen look choices.
    None of that needs an engine change, and several items above shouldn't be
    judged until it's done.

### Cartographer — what to move next (`cartographer/docs/engineering/afterhours_gaps.md`)

Cartographer checked itself at `b835218b` against `4f72c1ca` and ordered
these by leverage, so this section keeps its order. Its older sections now say
plainly that they record what was missing at the time, not outstanding
tickets.

- **Keep spatial voices attached to a source.** `sound_system` has a
  listener, `spatial_gain`, buses, fades, recording, and `play_at`, but
  `play_at` (`src/plugins/sound_system.h:940`) computes the gain once and
  returns a bool, so the library can place a fixed one-shot and nothing
  that moves. Cartographer's `follow_active_calls` follows the camera
  every frame, yet `play_bird_call` still copies a position when the call
  starts. The ask is a handle for each playing instance that accepts a new
  position, re-evaluates on listener changes, and stops safely when its
  source disappears, with the one-shot call preserved. The handle has to
  go stale on reuse, because an old handle moving a new voice would be
  worse than no handle at all. Two overlapping instances of the same
  sample are the test: moving one across the listener exchanges its left
  and right energy without touching the other. Don't switch the game over
  blind, though. `spatial_gain` adds the side term to pan
  (`0.5 + 0.5 * side`) and attenuates as `reference / distance`, whereas
  Cartographer subtracts a spread term and uses `1 / (1 + (d / falloff)^2)`,
  so someone needs to check actual left and right channels on each backend
  and match the game's curve rather than silently replacing it. Ambient
  loops want the same treatment with a point or a game-supplied
  closest-point function, plus one wrinkle worth keeping: the river picks
  the strongest reachable sample, which needn't be the nearest when gains
  differ. A distant bird likewise wants a continuous filter where the
  backend supports one, or synchronized near and far samples elsewhere, so
  crossing a threshold doesn't restart the phrase. Perch choice, species,
  song spacing, and the distance curve itself stay in the game.
- **Make shader fallback observable in tests.** `graphics::load_shader`
  returns a `ShaderType` and nothing else, and the raylib backend simply
  passes raylib's result through, so the library has no load result, no
  fallback reason, and no per-run collector an E2E runner could assert
  against. Cartographer's `checked_shader` therefore warns and keeps
  drawing, while `scripts/check_water_shader.py` has to parse the process
  log because a successful render can be the fallback shader. Add a named
  load result and a failure collector, and leave the release fallback and
  the choice of required shaders in the game. A missing vertex output must
  fail a rendered test even when the frame isn't empty, and the next clean
  scene mustn't report stale errors.
- **Recover related saves as a unit.** `files::write_string_atomic`
  (`src/plugins/files.h:303`) protects one file well, and `save_file_data`
  gives binary callers the same path, but nothing groups writes. A map
  submission saves the sheet and then records progress, so killing the
  process between them can leave a pair that never existed together. The
  game should propagate `write_progress`'s error first, since it currently
  logs a failed second write and carries on. For shared use, the ask is a
  recoverable group of writes with a commit marker and idempotent replay.
  Grades, filenames, and whether the player may travel stay local. Close it
  by killing a test process between the writes and showing that reload
  produces the previous pair or the new pair, never a double-counted
  submission.
- **Let a temporary input mode borrow specific controls.**
  `ProvidesLayeredInputMapping` holds one `active_layer`, and its collector
  polls that layer only, so an overlay can't take the sticks it needs while
  walking continues underneath. Cartographer's walking and map bindings
  both use the sticks, which is exactly the collision. An overlay should
  consume particular axes and buttons, pass the rest through, and clear
  held inputs on cancellation, disconnect, and focus loss. The test is a
  held drawing overlay: movement continues, a cursor axis can't turn the
  camera, and releasing the overlay mid-stroke neither adds a mark nor
  triggers an interaction.
- **Make a running command different from a retried check, narrowed.**
  Part of Cartographer's complaint is already fixed, because the runner
  holds dispatch while any command pends, so the following screenshot
  shouldn't run early on main. The contract underneath is still missing,
  though. `CommandState` knows only ready, retry, and consumed,
  `wait_until` rearms failures in a way its own comment calls safe only for
  checks, and cleanup times an ordinary command out after 30 frames.
  `walk_to` survives by resetting `cmd.frames_alive = 0` every frame and
  owning the active entity id, stuck window, and key release itself, while
  the wrapper still special-cases `walk_to`, `chase_duck`, and
  `survey_point` in `blocking_command_pending`. A handler should be able to
  own a pending command that starts once, reports progress, and releases
  its input on completion, cancellation, or timeout, with a diagnostic
  callback for the stuck case. Drive it into a wall and the script should
  name the obstacle, release movement, and fail once. Path steering and the
  stuck threshold stay in the game.
- **Compare rendered frames at a declared logical size.**
  `screenshot_baseline.h` shipped the tolerant diff Cartographer asked for,
  but `diff_images` returns no size match whenever dimensions differ, so the
  game still resizes captures before comparing them. The remaining ask is
  opt-in logical-size normalization and a region comparison between two
  captured frames, with strict size matching kept as the default. The same
  scene at 1x and 2x may pass, while removing a landmark must still fail.
  Never stretch across different aspect ratios, and never rewrite a
  reference to make a comparison pass. Preserve the game's failure images
  and its explicit update switch when it migrates.

Three smaller pieces are worth extracting, and Cartographer is careful here
about not moving whole game systems upstream. Surface sampling could become
a reusable indexed grid, since `SpatialGrid2D` buckets AABBs and doesn't
answer a dense palette lookup; the extraction has to preserve half-open
upper bounds and the empty result for missing cells, with tests for negative
origins, adjacent maps, and the last cell. Ordered world cleanup is the
broader one. `app_states` has enter and exit hooks, `shutdown()` deletes
everything before the backend dies, and `reset_for_new_session()` clears the
collection, but none of them covers a level switch inside the same state.
Cartographer's `teardown_world` releases GPU data while entities still
exist, clears borrowed references, and then destroys level entities, still
listing each cache by hand. Scope-owned callbacks in those phases would let
a partial load cancel cleanly, and Park to Gym to Museum to Park shouldn't
fire old callbacks twice or lose app-owned settings. Local steering is only
a candidate for now. `pathfinding.h` takes a walkability callback but has no
direction-fan search, and Cartographer has two fans; extract the candidate
search only if a second game needs it, and then a fully blocked fan mustn't
move the agent.

### WM — reference pass, widget labs, and the mixer form (`wm_afterhours/docs/AFTERHOURS_GAPS.md`)

WM matched 26 referenced screens to their mocks and built labs for the
rating, segmented-control, alert, and gradient widgets plus the runtime
plugins. It also reproduced an older crash on `4f72c1ca`, which belongs in
this round even though the crash itself isn't new.

- **The headless screenshot runner still dies on the second resolution.**
  The first PNG succeeds, and then `reset_screen_state` reaches
  `invalidate_entity_slot_if_any` (`src/core/entity_collection.h:405`) with
  an out-of-range slot. WM saw it on all six screens in the pass, including
  four existing game menus, with slot 30 for `folded_log_lab` and slot 75
  for `mixer_form_lab`. Separate invocations work. The reproduction is
  `nice -n 10 ./output/ui_tester.exe --headless-screenshots /tmp/wm-res
  --screen folded_log_lab --resolution 480p,1080p --capture-frames 15` in
  wm_afterhours. This collection didn't rerun WM's binary, but the code path
  is where WM says it is: `merge_entity_arrays()` invalidates temp
  entities marked for cleanup, and WM's reset marks UI entities in both the
  default and UI collections before cleaning both. Ownership between that
  reset, singleton registration, and library lifetime is unresolved, so
  check that before softening the error. Close it when both PNGs match
  separate-process captures in either order.
- **Rotated subtrees don't rotate everything.** This is fresh evidence for
  WM's F2 subtree-transform ask rather than a second ask. In the batched
  renderer, `add_custom` carries no rotation at all, so a custom draw gets a
  shifted rect and draws unturned. `add_border` likewise takes no rotation,
  and the per-side and dashed border paths pass `0.0f` explicitly, even
  though outlines, gradients, text, and images beside them do rotate. The
  slider completes the set by mapping raw mouse x against its unrotated
  rect. ParcelCorpsSettings therefore draws its bezel as fills, turns custom
  draws about their own centre, and unturns the pointer before mapping,
  while DeadSpace's plates rotate themselves to stay aligned with their
  text.
- **Rating and segmented control hide keyboard focus.** Each star and each
  segment is a button and its own Tab stop, but both widgets put children in
  a focus cluster, and the ring climbs to the cluster root, so nothing says
  which child has focus. Neither widget adds a tray, a left-right listener,
  or select-on-focus, although the library has all three elsewhere. Left and
  Right therefore don't move focus, and selection doesn't follow it. Rating
  also has no hover preview, read-only mode, or star colour, since it takes
  accent and muted from the theme. Segmented control has a plain defect on
  top of that: it doesn't clear `config.label`, so naming one that way paints
  text behind the segments. The arrow-versus-Tab question is already D38 in
  `todo.md`; what's new here is two concrete widgets waiting on that
  decision, plus the label bug, which doesn't need one.
- **Alert doesn't scale or wrap.** Its title and message are fresh labels
  with the default 50px component height, so 12px padding makes a titled
  alert 124px and a message-only one 74px. The 28px icon and 32px close
  target are pixel constants too. Because those labels don't inherit the
  caller's config, the caller font never reaches the title or message, and
  long messages clip instead of wrapping. The close target is a clickable
  div with a debug name but no accessible name, which sits oddly next to the
  alert root, where accessibility was done properly.
- **Gradients ignore the box they fill.** `GradientFill` is two stops and a
  horizontal bool, and both renderers draw it as a plain rectangle. Rounded
  corners don't shape it, hover doesn't touch it because the gradient branch
  excludes the colour branch, and there's still no rounded-gradient or clip
  primitive. Offsite, Guess Who, and Secure Tunnel band around that by hand.
  The same screens found that a widget carries one `HasLine`, so drawing a
  cross takes two widgets.
- **Text effects stop short.** A `TextShadow` is a colour and an offset, so
  "soft" only means a fainter copy, not a blurred one. There's also no
  horizontal squeeze, gradient fill, or chromatic pair. Flight's bloom is
  therefore a translucent stroke, Islands uses letter spacing for the mock's
  84%, and DeadSpace keeps one cyan shadow. Large display type trips the
  overflow indicator as well, unless its box is much taller than the CSS line
  box, because the fit check compares measured text height against the
  container. That one needs a minimal case before anyone changes the
  measurement, since it may be the indicator telling the truth about a box
  the mock sized differently.
- **`form::slider` can exceed its row, and labels keep a fixed height.** WM
  measured this rather than inferring it. At 854x480 each Level row was
  224px wide, the label took 33px, and the slider took its fixed 200px,
  putting the right edge 9px outside the row. At 1920x1080 the row grew to
  504px and the slider was still 200px, while the Trim stepper stayed 128x36
  and labels stayed 44px tall inside a 37px row. The sizes live in
  `SettingRowConfig`, which even has slot overrides, but `form` and the
  `setting_row_*` convenience functions build that config internally and
  expose only a row `ComponentConfig`. Callers can't reach the slot sizes
  without dropping to the full function. WM now gives rows more space at 480p
  and reserves 44px for labels, with `383_mixer_form_lab.e2e` checking
  containment after a resize. Let controls shrink to the space after the
  label, or expose slot sizing through `form`, and verify the original 224px
  case without WM's accommodation, pointer hit bounds and stepper arrows
  included. To reproduce it, set `inset = 20.f` and `min_height = 0.f` in
  WM's `MixerFormLab.h` and run `nice -n 10 ./output/ui_tester.exe -w 854
  -h 480 --layout-summary mixer_form_lab`.
- **`form::integer` enumerates its whole range and can overflow.** This one
  came from source review, and the source says the same thing. The helper
  builds a fresh string for every integer on every frame, then increments an
  `int` after emitting `max_value`, so even `[INT_MAX, INT_MAX]` overflows.
  `value - min_value` and `min_value + idx` can overflow for a wide signed
  range too. WM's mixer uses small bounds and can't trip it, which is why
  this is a library defect waiting for a caller rather than a screen bug.
  Step the numeric value directly, or reject unsupported spans before
  allocating. Test the singleton endpoint under UBSan with a timeout, plus
  negative values and a limit narrowed while editing. Reversed bounds don't
  need handling, because the helper already swaps them; they only need a
  test saying so.
- **The December 14 plugins don't all reach a screen.** Half of this is WM's
  architecture, and it shouldn't be filed as a library defect. A
  `CommandRegistry` is a system that a host must register before the unknown
  handler, and a lambda system is a genuine `SystemBase`, but WM screens
  never see the `SystemManager`, so the lab calls `once(dt)` itself and can't
  offer a real command. Registration order is documented and the unknown
  handler names it in its error, which leaves a host-side hook as the honest
  ask. The other half is small library surface, though. `AssetPack` can't
  list its keys, look decisions have no serialization or unregister, and
  `deterministic_clock::seed_for` can't express "no seed": `clear_seed()`
  correctly makes `has_seed()` false, but `seed_for` then falls back to 1337,
  so cleared and seeded-with-1337 produce the same stream.

### Corrections, closures, and adoption traps

Cartographer's December 17 pass retired as much as it filed, and that half
matters here because the November list below would otherwise keep asking
for shipped work. The library now has `sound_system` with pools, buses,
fades, a listener, recording, and `expect_sound_played`; it has
`trigger_volume` with enter, exit, and smoothed presence; it has
`has_singleton<T>` and `get_singleton<T>` beside `EntityHelper`; and it has
`screenshot_fresh`. The remainders are the ones above, mainly moving voices
and ambient policy, not the original absence. Two November details still
aren't there: `PlayRecord` carries name, bus, volume, pan, pitch, and
position but no time, and there's still no library switch for audio off in
headless runs.

The rest of Cartographer's closures check out as well. Shared test handlers
and the unknown-command allowlist are adopted, pinch input ships with
`HandlePinchCommand` and a consume-once delta that the game still has to
route to the active view only, and look decisions ship in
`plugins/look_decisions.h`, with the game keeping its frozen demo defaults
in an adapter until saved, CLI, and frozen choices have tests. Level
teardown and screenshot baselines are adopted in part,
which is why only ordered scope callbacks and logical-size comparison remain
above. Audio buses didn't need a new item either. The facade's
`set_bus_volume` already forwards to both the sound and music libraries and
reapplies volume to loaded names, so Cartographer's work is connecting its
own paths and checking that muting a bus silences a playing loop and the next
one-shot together. Sokol is the exception, because `apply_volume` is still a
no-op off raylib, and that's Replant's G4 from the fourth collection rather
than anything new.

Three adoption traps are worth recording without turning them into tickets
they aren't. `deterministic_clock` has the public frozen and seed calls
Cartographer should use instead of exposing `detail` storage, but its seed
mixer differs from the game's, so the game mixer should stay until a
frozen-frame comparison proves a deliberate migration. The spatial grid's
`query_radius` forwards to `query_aabb`, so it returns bounding-square
candidates and not an exact circle; Cartographer populates the grid while
`visit_cells` still reads its dense layers, and it should compare result
sets, including a corner outside the radius and a collider spanning cells,
before deleting either index. An exact-radius name or a documented candidate
contract would help, but the collision filters belong to the game.
`AssetPack` is the sharpest trap. It reads `APAK` v1 and can't list keys,
validate entry ranges beyond a failed read, or carry the compression, CRC
checks, directory listings, raylib callbacks, and loose fallback that
Cartographer's overlay has. A member named `apak` isn't a migration. Share
the reader interface first if this moves at all, and test truncated tables,
duplicate paths, pack-first reads, and a remount before replacing the game
reader.

Quiet projects were rechecked rather than assumed. No other consumer has
commits since December 14: Hanabi, Floatinghotel, Kart, Armchair and its
puzzle, Pumpkin, MyNameChef, Prime Pressure, Wordproc, Voice_ah, Endless
Dance Chaos, Mailboy, Pharmasea, Pong, Tetr, Replant, afterhours-online,
Break-ross, Webhelper, and Pixels are all where the fourth collection left
them. `prime_pressure`, `pixels`, `break-ross`, `webhelper`, `template`, and
top-level `armchair_coach` still have no gap file of their own. The old
exclusions also still hold:
`hanabi/puffin_gaps.md` is about Puffin, Kart's four worktree copies are
identical 135-line snapshots that its live file supersedes, and
`voice_ah/afterhours_gaps.md` matches a working tree that's dirty in its own
repo, so the fourth collection's copy remains an uncommitted state.

## Original Cartographer list (November 2026, historical)

Filed by agents as they ran into friction, at the owner's ask on Nov 20
2026. Keep it for the evidence, not as a work list. The corrections above
say what shipped and what remainder survived.

### Audio

- No audio plugin. There is no sound/music channel management, no pooling,
  no 3D placement (volume falloff + pan from a listener), no loop
  start/stop with fades, and no settings-bus routing. Cartographer
  hand-rolls all of it three times over: the birdsong pool and
  `place_call` falloff/pan in `src/bird_audio.cpp`, the settings preview
  cards in `src/journal_systems.cpp`, and per-trigger `Music` stream
  channels in `src/sound_triggers.cpp`. A small audio plugin (load and
  pool sounds/streams, per-bus volumes, `place(sound, position, listener)`,
  loop fade in/out) would delete most of that code.
- No fake/recording audio backend for the e2e plugin. Tests cannot assert
  "this sound played at this volume" without the game adding its own
  tracking state for e2e to read (`BirdAudio.songs`, `SoundTrigger.plays`,
  a `Footsteps` counter component). A recording backend that logs play
  calls (name, volume, pan, time) in test mode, plus a built-in
  `expect_sound_played` e2e command, would remove that per-game state.
  Related: "audio off in headless runs" is a game-side global
  (`AUDIO_DISABLED` in cartographer's `main.cpp`); the e2e plugin could
  own that switch.

### Gameplay primitives

- No trigger volume / zone helper. "Is the player inside this box, did
  they just enter/leave, fade something while inside" is written from
  scratch per use: cartographer has a submission zone, tutorial rings,
  pond zones and now `SoundTrigger` areas, all with their own AABB checks.
  A `Zone` component plus a system emitting enter/exit/inside state (and
  an optional smoothed 0..1 presence value) would cover all four.
- Singleton access helpers live in the game (`has_singleton<T>` /
  `get_singleton<T>` in cartographer's `cart_system.h` wrap
  `EntityHelper::get_singleton_cmp_enforce`). These two one-liners are
  needed by almost every system; they belong in afterhours core next to
  `EntityHelper`.

### E2E testing

- The `screenshot` command captures the render texture from before the
  current frame, and plain `wait` skips rendering except its last frame,
  so "teleport, aim, screenshot" can quietly save a stale frame (hit this
  shooting review screenshots for the gym sfx wing: two shots came back
  as identical empty sky). A screenshot variant that forces one fresh
  render before capturing would make review shots reliable.

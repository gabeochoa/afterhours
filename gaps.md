# gaps — what's duplicated across the games, 2026-12-19

This list comes from a different question than the collections in
`afterhours_gaps.md`. Those record friction a project noticed and filed.
This one asks what the games quietly built without filing anything, and
which of it every consumer would benefit from having here instead. The
answer is mostly scaffolding rather than UI. The earlier collections
caught the missing widgets, text, input, and e2e commands, while save
data, test harnesses, build and release files, and a few large mechanisms
never got an entry because each game solved them locally and moved on.
Not commitments, just the list.

The review covered all 23 consumers under `~/p/` that vendor afterhours:
MyNameChef, armchair_coach and its puzzle, break-ross, cartographer,
endless-dance-chaos, floatinghotel, hanabi, kart-afterhours, mailboy,
pharmasea, pixels, plant-the-wasteland, pong-afterhours,
prime_pressure, pumpkin-beachball, rockbottom, template,
tetr-afterhours, toss, voice_ah, webhelper, wm_afterhours, and wordproc.
Clone mining over normalized token shingles found 82 strong
cross-project clusters, 291 files and about 33,000 lines, after
excluding vendor copies, worktrees, caches, and output. Reviewers then
opened the implementations behind those clusters, and a separate pass
rechecked every candidate against this repo and 86 gaps files, including
hanabi's full file and the decisions and triage folders in wm_afterhours.
Roughly a third of the first candidates didn't survive that check, because
filenames mislead and several claimed mechanisms weren't in the code.
Anything already filed stays out of the ranked list below, even when this
review found more consumers than the original entry knew about.

Two negative results are worth keeping up front, since they rule out the
obvious expansion. Component design doesn't repeat: field-set matching
over 496 components found only four cross-project pairs sharing three or
more fields. E2E vocabulary doesn't repeat either, with 12 of 797 command
names appearing in more than one project. Afterhours doesn't need a
component library or shared game commands. The duplication sits in
infrastructure, and that's where this list stays.

This repo moved while the review ran, so the list was rechecked against
`cc889090` after pulling, not the `4f72c1ca` most reviewers read. The
fifth collection's implementation narrows a few items rather than closing
them. File groups now recover related writes as a unit, screenshot
baselines compare logical sizes and regions, level scopes clean up in
phases, and spatial voices follow their source. Save slots should build
on file groups, and in-memory frame assertions lose most of their size.
Nothing in that round touched build scaffolding, profiles, coroutines,
the canvas, or serialization.

## Ranked: broad scaffolding first, local mechanisms last

The ranking weighs projects affected, lines removed, and genericity, then
discounts for extraction cost and for coupling a game would have to fight.
Cheap items that should happen early anyway say so where they sit. Pure
data structures a game can write just as well rank below anything that
needs the runner, the renderer, the entity collection, or the build.

1. **Ship shared build, release, and Sokol scaffolding.** Ten projects
   share template's Makefile family and four share Prime Pressure's, yet
   nobody filed shared game build files in any collection. The copies
   carry the same warning block, the same pkg-config and codesign lines,
   and in four cases the same stray Windows raylib include path.
   Template compiles settings without `vendor/yyjson/yyjson.c`,
   `tools/web.mk` handles raylib only, and `tools/mk_bundle.sh` dies on
   Windows. Plant therefore hand-wrote Emscripten, a shell, an itch zip,
   and `~/p/plant-the-wasteland/tools/web_test.py`, which fails on JS
   exceptions or a blank canvas and proves localStorage landed. That's
   the sort of test every web build wants and only one game has.

   The donors are better than template, and the shared file shouldn't
   start from it. MyNameChef's `makefile` genuinely cross-compiles
   Windows from macOS with `zig c++ -target x86_64-windows-gnu`, keeps
   separate coverage object trees, and works around zig shipping no LLVM
   profile runtime. Pharmasea's `build.zig` walks `src/`, sorts for a
   stable cache key, and adds `files.cpp` and yyjson as C, which is the
   Zig half. Puzzle's `package.mk` isn't a donor here, since its Windows
   branch runs under `Windows_NT` and zips locally. The ask is
   `tools/game.mk` keyed by app name, sources, and backend, a Sokol
   branch in `web.mk`, Windows packaging, version stamping, Zig step
   helpers, and a parameterised web smoke test. Floatinghotel already
   filed the Objective-C++ window half of `sokol_impl`, so that slice
   stays with its entry; canonical app scaffolding remains new. Steam
   packaging, capture grids, and marketing clip cuts from cartographer
   belong in the same work, best done beside a real release, because
   that's when app ids and signing details get tested. Close it when a
   new game builds desktop, web, and Windows from the shared file with no
   copied Makefile, and when template links against current main.

2. **Add a profile and save layer: progress, slots, autosave, and
   document lifecycle.** This is the broadest unfiled runtime layer, and
   the small games prove it mostly by omission.
   `~/p/rockbottom/src/game.h:16` has fourteen badges, personal bests,
   and a 1,000-stone pile, but it saves none of them. Tetr has no high
   score, and pong and pumpkin don't persist campaign or character state.
   Games that did build it built different halves. Cartographer's
   `src/map/map_save.cpp` puts thumbnails in save headers, rotates
   autosaves, and falls back from corrupt saves, while several files
   parse its progress file independently and settings has absorbed
   unlocks and ranks beside volume sliders. Pharmasea enumerates slots
   from headers, plant built the fullest small-game panel with
   export/import and an armed reset, and wordproc's
   `src/editor/version_history.h` is a clean, pure 254-line donor for
   snapshots, beside recent files, launch recovery, and cleanup on real
   save. Wordproc also sets its dirty flag by hand at about a hundred
   sites, even though the buffer already bumps a version on every edit.

   Ship data rather than art, because pharmasea's eight slots are a
   diegetic save room and no shipped screen would fit that game. The
   generic core is a typed progress store for flags, counters, bests,
   badges, and unlocks; a slot catalogue that lists headers and
   thumbnails without decoding payloads; autosave rotation on top of the
   file groups that just shipped; and recent files with timestamped
   snapshots for editors. Dirty state should come from
   `saved_version != version`. A checksummed, copy-pasteable envelope
   with a written-at stamp covers the neighbouring copies at once, since
   `storage_codec.h` has magic and version but no checksum or public
   base64, mailboy's share strings validate shape without one, and
   plant's offline progress needs clamped elapsed time without the
   library deciding what an hour away is worth. Neutral pause and
   settings screens remain unproven for raw-draw games, so they shouldn't
   block the store. Cartographer donates slots and rotation, pharmasea
   header enumeration, wordproc version history, and MyNameChef the cloud
   shape — fetch, refuse a bad checksum, write local only after a
   successful restore — though its unauthenticated user id shouldn't
   donate identity. Close it when rockbottom persists its badges without
   new save code of its own, and when a kill during autosave reloads the
   previous pair or the new pair.

3. **Promote the coroutine in-process test app.** Three Prime Pressure
   lineage copies exist and have diverged, from break-ross's clean
   148-line `src/testing/test_app.h` to prime's 920 lines of mostly order
   vocabulary, and nothing in this repo uses coroutines at all. The gaps
   corpus is entirely about `.e2e` scripts, so this isn't a re-proposal.
   MyNameChef supplies the best argument, because it reinvented the
   harness without coroutines: `src/testing/test_app.cpp:68` throws to
   yield, re-runs the test from the top each frame, and needed
   `remember_int` and `test_int_data` for values that cross a wait. Its
   83 tests couldn't use prime's real version, so the need is proven
   rather than inferred.

   Scripts were the right choice for game vocabulary. A coroutine test
   does a different job, since it holds local state, loops over generated
   cases, and asserts on C++ structs without registering a command for
   every question. Put the awaitables, `TEST()` registry, frame budget,
   and list/run flags in an opt-in testing plugin wired to the library
   injector. Prime's one-input-per-frame pacing should survive as a
   policy, because it makes typing tests readable, while its private
   queue shouldn't. Break-ross donates the core, wm_afterhours is the
   better behavioural reference because its tests exercise real UI, and
   Chef donates vocabulary rather than mechanism. The cheap companions
   are numeric state assertions — `state_commands.h` still compares
   strings for equality, so pong wrote `gt`/`lt` twice and pharmasea
   built operators over registered sets — plus a rig that absorbs the
   injector's one-frame delay. Capability tags are already filed; tiers
   and numeric comparison aren't.

4. **Isolate e2e runs, and take the test instrumentation nobody will
   write twice.** Hanabi has 292 `# env:` headers, a private HOME per
   run, and seeded order shuffling, while
   `tools/e2e_parallel_runner.py:266` inherits the environment and
   overrides only TMPDIR and ports. Games can therefore inherit each
   other's saves, which matters more than it sounds given the app-name
   collisions below. Toss symlinks subsets because the runner has no
   tiers, pharmasea filters `@slow` and `@xfail` headers in its own
   shell runner, and cartographer batches by level with solo reruns.
   Folding env headers, HOME isolation, seeded order, tiers, and
   batch-with-rerun into the runner is one coherent change.

   The instrumentation beside it is the part worth not losing. Hanabi's
   `scripts/gate_audit.py` deliberately reintroduces named defects and
   checks which gate goes red, including the lesson that a defect big
   enough to trip the watchdog proves nothing. Its soak and latency
   probes fail on memory slope and event-to-ink rather than noisy single
   readings, and thread CPU time is a real delta for the profiler. Ship
   those as tools plus an opt-in header, with each project supplying only
   its defect table and scenes. WM's Python MCP client and interactivity
   probe belong here too, since wm wrote JSON-RPC twice and the probe
   catches controls that do nothing; default MCP wiring is already filed
   and shouldn't be bundled in as new. MyNameChef's shared-code
   compatibility hash is the smaller sibling. It discovers the gameplay
   source set, hashes path plus content, and bakes the result into both
   binaries, where pharmasea hashes a hand-bumped version string and
   pumpkin keeps a protocol version beside a game hash. A tools script
   and a documented handshake field cover client/server skew, save
   invalidation, and pool version gating at once. The recent
   logical-size and region screenshot comparison narrows Chef's in-memory
   frame capture to a residue worth taking with this work: named frames
   held in memory, and before/after assertions in logical coordinates
   that don't need a committed baseline. A documented lightweight
   unit-test setup is weaker but real, since 178 test files carry their
   own `main` and only 13 use the vendored Catch2.

5. **Extract cartographer's raster drawing canvas, history and lasso
   first.** This is the strongest large runtime find, even though one
   game sits behind it. Cartographer's gaps ask for texture sub-updates
   and capture, and puzzle filed 2D pan/zoom, but nobody named the
   drawing surface itself. It lives across
   `~/p/cartographer/src/components/map_canvas.h`, the lasso, pixel
   history, stroke input, and canvas transforms. The implementation has
   the details a second game would otherwise rediscover: strokes space
   round stamps by speed so fast movement doesn't dot, lasso builds a
   scanline mask and can lift, move, commit, or cancel pixels, and
   history records only the stroke's dirty rectangle with paired patches
   and coalesced slider edits. `command_history.h` has an abstract undo
   stack, but it knows nothing about pixel patches, dirty-rect uploads,
   or gesture coalescing.

   Internal duplication supplies the second consumer. Mouse and gamepad
   strokes implement the same dab-and-history sequence separately, and
   `src/signature.h` reimplements stroke capture and PNG export for a
   signature pad. Layers, dirty rectangles, texture sync, brush dabs,
   lasso, and `PixelHistory` can live in an optional canvas plugin, while
   parchment, ink colours, seals, and labels stay in cartographer.
   History and lasso are already nearly standalone, so they can move
   before the full canvas, which mixes document and UI state.
   Cursor-anchored zoom, pinch, fit, and world-to-screen are already in
   wm's gaps file; rotation and metres-per-pixel mapping are new evidence
   for that entry rather than a second candidate. Close it when the
   signature pad draws through the same code as the map, and when undoing
   a fast stroke restores exactly its dirty rectangle.

6. **Ship component-tuple world serialization, with a compressor that
   compresses.** Pharmasea's
   `src/serialization/world_snapshot_blob.cpp:27` builds a serde table
   from a `ComponentTypes` tuple, writes a per-entity version word and a
   component-presence mask in stable tuple order, and serves save slots,
   network sync, and entity round-trip tests from one blob. Around that
   core sit the details a second game would rediscover: compression only
   when smaller with a decompression cap, a dynamic-only mode that
   preserves the client's static walls, all-or-nothing decode before
   replacing entities, a compile-time checksum over the tuple's type
   names, and post-deserialize fixups that clear dangling held-item
   references. Pumpkin's hand-written snapshots and any future save game
   are the consumers. Chef is counter-evidence in the useful sense, since
   its JSON DTOs show exactly which games shouldn't use this.

   Two adjacent entries don't cover it. Pharmasea's G-P18 asks for the
   migration envelope around this blob, and Chef's AH-06 asks for named
   JSON codecs that deliberately avoid serializing every runtime
   component. What shipped doesn't do it either, because `snapshot.h`
   projects pointer-free DTOs one component type at a time and
   `storage_codec.h` is a text envelope. A supporting delta falls out
   immediately: `compress_data` in `src/compression.h:235` emits stored
   DEFLATE blocks, so the library's compressor currently doesn't
   compress. Cost is medium rather than low, since the donor reaches into
   `Entity` internals, zpp::bits lives in afterhours-online rather than
   core, and positional payloads shouldn't ship without the migration
   story attached. That's also an argument for the library owning it.
   Only the library can offer a supported seam into entity storage.

7. **Add a command catalog, so one table drives menus, palette, and
   settings.** Wordproc declares its commands four times and the copies
   have drifted. Its action map binds about a hundred actions, menu setup
   types shortcut text again, a test copy already disagrees about Save
   As, and dispatch uses raw indices that shift when someone inserts a
   row. Hanabi solved the same problem properly in `src/shortcuts.h` and
   `src/ui/settings_catalog.h`, where one table drives palette, menus,
   and settings search; floatinghotel's bindings are a smaller version.
   This repo has the parts separately. The command picker's entry is four
   strings, `MenuItem` has no id, and nothing ties a command to its
   shortcut, menu, toolbar, palette, and help.

   The ask is a data-only `CommandCatalog<Id>` with category, description,
   binding, enabled and checked predicates, and search terms, with
   shortcut text formatted from the binding instead of typed beside the
   label. Games benefit directly, since pause menus, rebinding screens,
   and controller help drift in exactly this way. Hanabi donates, wordproc
   is the migration test, and exact modifier matching for Ctrl+Z versus
   Ctrl+Shift+Z needs confirmation in current input before anyone calls
   wordproc's action map pure lag.

8. **Name anchored text ranges, then narrow the text storage question.**
   Wordproc reimplemented one offset-adjustment rule at least six times.
   Character styles, revisions, chips, hyperlinks, bookmarks, and the
   table-of-contents range each shift or clip ranges separately, while
   the good mechanism underneath is a pre-edit hook fired by every
   mutation including undo, plus expected-text verification that lets a
   stale mark go quiet instead of colouring the wrong words. A roughly
   200-line header should name what wordproc encodes implicitly: gravity
   at each end, shifting for an edit, and optional verification. Search
   hits, spell squiggles, chat mentions, journal links, and diff marks
   all need it, so this is broader than a word processor feature.

   The buffer itself needs harder narrowing. The text input storage
   header invites a gap buffer and ships only `StringStorage`, but its
   `str()` copy defeats the point, so the concept needs API repair before
   wordproc's honest 291-line gap buffer can land. Its 4,709-line
   `TextBuffer` should stay put, and hanabi transcripts shouldn't be sold
   as a second editor, because they're read-only. Snapshot history fits
   beside this work: wm's theme builder coalesces consecutive-frame
   edits, so a slider drag becomes one undo step, which neither command
   history nor text snapshots currently do.

9. **Publish consumed CLI flags, and let games reject the rest.** This
   ranks here on size, but it should happen before another game copies a
   parser, because it already has a live failure. Pharmasea's allowlist
   in `src/cli_args.cpp:58` hand-lists library flags exactly as toss does,
   and it has fallen behind: `--update-baselines`, `--timeout`,
   `--screenshot-dir`, and `--test-script-dir` aren't in the list, so the
   game exits on flags this repo documents. The same file then runs argh
   and five manual argv rescans, plant and pixels each wrote a
   `--seed=N` lambda, and argh sits in 17 vendor directories overall.
   `parse_e2e_args` in `src/plugins/e2e_testing/harness.h:69` is right to
   ignore flags it doesn't own. It just needs to publish the names it
   consumed, after which a small header can declare typed game flags,
   print real help, and reject what's left. Toss donates the behaviour
   rather than its duplicated list. Close it when adding a library flag
   can't break a strict game.

10. **Move the procedural model kit and content pipelines into tools.**
    Cartographer's `scripts/valley_models/common.py` builds polygons,
    lathes, and extrusions, checks z-fighting and degenerate solids, and
    writes glTF by hand. Pharmasea's `scripts/generated_models/common.py`
    says in its docstring that it mirrors cartographer, and clone mining
    made the pair its top verbatim match. Pharmasea also carries a
    duplicated software rasterizer inside itself, plus an in-game museum
    whose audit fails on fallback cubes and builds contact sheets. The
    kit, glTF writer, validation, stale rebuild, and contact-sheet
    preview belong here; models, palettes, and tile units don't.

    The neighbouring pipelines need the same treatment before conventions
    drift further. Fourteen cartographer scripts redefine `write_wav`
    with different RMS conventions, pumpkin's sprite dimension and
    cutting scripts are generic, and input already looks for a
    `gamecontrollerdb.txt` that this repo doesn't bundle. Glyph auditing
    should reuse `font_coverage.h` to scan strings a game actually
    contains, rather than copying puzzle's Python cmap parser. A named
    scene tour with setup, settle time, and deterministic seeding should
    join the gallery capture work below, while the video sink underneath
    remains filed.

11. **Take dialogue babble and procedural SFX while both donors are
    clean.** `~/p/voice_ah/src/voice.h` is a complete 1,082-line speech
    plugin sitting in a demo app. It folds UTF-8 to syllables, plans a
    typewriter reveal with punctuation pauses, returns byte offsets for
    the UI, and synthesizes four babble styles through formant resonators;
    it's pure, deterministic, and tested offline. Voice_ah's gaps file
    asked only for the plumbing underneath, all of which has shipped, and
    never offered the synth itself. Plant supplies the neighbouring half,
    since the library has exactly `synth::beep` while plant has
    pentatonic plucks, taps, filtered noise, stingers, and a pure rate
    limiter that caps rapid actions and walks notes up a scale. Pong,
    pumpkin, and pixels show the alternative: bare sines or silence.

    Ship babble as samples plus a reveal plan, leaving playback to the
    sound library, and put tone, pluck, noise burst, arpeggio, limiter,
    and scale ladder in the synth header. Folk and goblin content can be
    presets. Demand for babble is still inferred from static dialogue
    boxes rather than proven by a second consumer, but both donors are
    nearly free to carry, which is why this doesn't wait with item 16.

12. **Ship a named texture atlas, packer through runtime.** Pharmasea has
    the complete loop: `scripts/generate_texture_atlas.py:55` grid-packs
    a folder of PNGs into a sheet plus a JSON region manifest, and
    `src/libraries/texture_atlas.h:31` loads both through `Library<T>`,
    draws regions by name, and serves four live atlases. The next
    consumers are already visible. Toss wrote its own atlas header whose
    TODO literally asks for the manifest loading pharmasea has, while
    Chef's packer writes a grouped atlas JSON that nothing consumes,
    because dish sprites still use hand-maintained grid indices. This repo
    isn't starting from zero, since `impostor_atlas.h` packs placements,
    but it has no image composition, no manifest, and no runtime loader.
    Concrete texture, shader, and font libraries rewritten over
    `Library<T>` in pharmasea, Chef, and kart are the related smaller
    item; sound and music already got extracted properly, and the backend
    question is the only real work.

13. **Promote fuzzy search with ranges, then markdown and code tokens.**
    The command picker's private `match_score` is byte-wise and returns no
    ranges. Floatinghotel's `src/util/fuzzy_match.h` returns highlight
    ranges, and hanabi adds an inverted index and operator queries.
    Promoting fuzzy matching with ranges is the solid core, while the
    corpus index is more speculative and can wait. Markdown and lexing
    have two full consumers now: floatinghotel separates blocks and tokens
    from colour, whereas hanabi couples them in its syntax highlighter.
    Hanabi #438 marked markdown reparsing app-owned, so the honest
    argument is changed evidence rather than an unnoticed idea.
    Floatinghotel should donate the token and block layer, and palettes
    should stay in apps. Floatinghotel's named async registry can ride
    along at low priority, because e2e can wait for quiescence and name what's
    busy instead of reporting a bare timeout. AsyncSlot itself remains
    filed.

14. **Promote the gallery shell as devtools, with a real UI session
    reset underneath it.** WM's apparatus around about 180 screens is more
    reusable than any one widget: a registry, navigator, searchable tree,
    and HUD across 510 lines and 176 registration sites, plus a headless
    harness that captures screens across resolutions with settling and
    state reset. The gaps only say "if the gallery shell is ever
    promoted", so promotion wasn't proposed. The fifth collection fixed
    the entity reset crash that killed the second resolution, which
    removes the blocker rather than the ask; there's still no
    `reset_ui_session()` a host can call, and wm's fonts, categories, and
    singleton resets need to move behind callbacks. Streaming decoders
    sit at the same narrow level. Pure SSE parsing in hanabi,
    Content-Length framing in floatinghotel's JSON-RPC, and newline
    framing are real, but a general HTTP or WebSocket plugin for two
    desktop apps and no games would promise more than the evidence
    supports. Ship decoders and connection policy instead.

15. **Fill the small plugin deltas, which are cheap enough to review as a
    sequence.** None of these needs a plugin of its own, and grouping them
    is better than pretending otherwise.

    - `app_states.h` has enter/exit hooks and no stack, queue, or reason.
      Kart's navigation pushes and defers transitions, mailboy keeps three
      return fields and a `setState` owner that records reasons, and kart
      not using `app_states` at all is itself evidence.
    - Interaction arbitration is small now that trigger volumes and input
      prompts ship. Cartographer scans for nearest targets per feature
      and hardcodes prompt text; prompt formatting is lag, while choosing
      one candidate by radius and priority is new.
    - `random.h` has neither weighted pick nor a shuffle bag. Endless
      filters events by eligibility and picks by weight without repeating
      yesterday's types; its calendar and director stay in the game.
    - Secret redaction should be one header. Floatinghotel handles URL
      userinfo, auth headers, and secret flags with their arguments, while
      hanabi masks only JWTs and long tokens at render time. Logging,
      telemetry, and crash reports all need it.
    - Translation falls back to English only when a whole language is
      missing, so a missing key renders `MISSING_TRANSLATION` — despite a
      new comment in `translation.h` claiming untranslated keys fall back,
      which `get_string` doesn't do. Chef's Korean and Japanese maps cover
      9 of 23 keys, and pharmasea's local loader has the mirror-image bug,
      warning about missing keys while leaving the previous language in
      place. A completeness check over the enum belongs in the same
      change.
    - Terminal history and completion exist, but toss still wrote grave
      toggle, Tab, and history input itself. Puzzle thumbnails and
      endless's minimap likewise rediscovered that render targets can't
      nest mid-frame; the verified residue is a bake slot that returns
      last frame's texture, not a cache framework.
    - A typed stat table with temporary modifiers would delete real
      boilerplate. Pharmasea resolves base plus this hour's add, multiply,
      and divide mods, but about 200 of its lines are four hand-written
      switches mapping enum keys to fields. Chef built the additive-only
      cousin across five components, and its feedback-loop comments show
      the cost of not having one resolution rule. `tunable.h` handles
      developer overrides, not gameplay modifiers with lifetimes.
    - A final utility pass can take middle ellipsis for filenames,
      relative time and ISO parsing beside `local_time.h`, submenu flip
      logic, path globbing, hex view, keyed job dedupe for `jobs.h`, and
      the `[BOLD]`/`[COLOR:]` parser to styled runs, which already
      shipped without one. `RaylibOpOverloads` sits in ten projects, eight
      identical at 729 lines, with no gaps entry at all.

16. **Wait for a second consumer on the specialised pieces.** These are
    genuine mechanisms with one game behind them, and pulling them now
    would mostly freeze one game's assumptions. Puzzle's hot-reload host
    is valuable dev tooling, but it's macOS-only, names game symbols, and
    depends on already-filed stable component IDs. Cartographer's 3D
    ambient fields repeat camera-relative pools across wind, fireflies,
    and leaves, and its rope and path mover are real; pharmasea's rope
    isn't a second consumer, since it spawns hose segments along an A*
    path with no simulation, and the puzzle wire is one scalar sag spring.
    Mailboy's beat clock and tap latency calibration have one rhythm game
    behind them, although latency calibration is the part nobody should
    rewrite. Chef's async opponent pool — snapshot pool keyed by round,
    house teams for cold start, seed issue, verify by re-simulation — has
    no counterpart in the catalogue, scans a directory per request, and
    has no authentication. Hanabi's minimap scrubber and corpus index sit
    here too, since floatinghotel ships its minimap off by default and the
    copies differ enough that a shared widget is plausible rather than
    proven.

## Consumer work: delete where the library already won

Adoption lag isn't library work, but it belongs in this file because it's
where the next copy comes from, and because a few local deltas should land
here before the games delete anything.

The app names should go first, because they aren't cosmetic. Break-ross,
wm_afterhours, and wordproc still call `files::init("Prime Pressure")`,
wordproc in both `src/preload.cpp:45` and `src/main.cpp:837`, so they
plausibly share a save directory with prime_pressure. Nobody tested the
resolved directory on disk. MyNameChef is clearer: `src/resources.h:21`
defaults its save root to `cart_chaos` and nothing overrides it, so the
wrong name is provably the live one. A required app name at bootstrap or
build time would have caught both strings, and isolated test runs only
limit the damage until then.

Template cleanup has the highest leverage after that. `E2EApp::create`
and `attach` replace its runner, hand-written key commands, and
duplicated finished blocks; `present_render_texture()` replaces an
unscaled blit at the origin; library logging and profiling replace
`src/log/` and the 365-line profiler; and enum input, singleton helpers,
and settings load/save all exist. Webhelper shows where the old starter
leads, with an empty system base and its own eight-frame screenshot mode.
Keep the test-name overlay, the mock capture workflow, and the
one-source `APP_NAME` rule, then delete the rest. Template also has no
real pin — setup adds current HEAD — so its files have never been tested
against a fixed library.

The cleanest deletion wasn't claimed by any cluster reviewer. Clone
mining found `InputAction` in 16 projects, but `src/plugins/ui/context.h`
ships `DefaultAction` and `default_keymap()` with platform-correct text
chords. Break-ross's mapping contains only UI navigation and Chef's adds
a dead `Honk` left over from kart, so both can drop the file entirely,
and other games should keep only gameplay actions. Logging is mostly
deletion as well, though the stderr switch games keep for MCP comes from
this repo's own server and shouldn't be each game's problem. Settings
needs more care, since prime, break-ross, and Chef remember `loaded_from`
and write back there, and puzzle stages edits with restart flags.

Old pins explain most of the rest. Hanabi sits about 1,850 commits behind
and Chef further, so native dialogs, clipboard test mode, UTF-8 handling,
ellipsizing, wrap memoisation, letterbox, toasts, and sound libraries now
have library neighbours; wordproc's `src/extracted/` is dead code that
nothing includes, and kart's multipass renderer is dead in both kart and
Chef, which makes it a deletion rather than evidence. Pixels should bump
for Sokol audio and atomic saves, tetr should drop unseeded `rand()` and
its own FPS code, and voice_ah can stop calling raylib audio directly.
Resource roots are the exception worth fixing upstream first, since files
resolution isn't linked into unit-test binaries and doesn't cover
`output/` beside `resources/`.

Pharmasea and cartographer need more caution, because both sit near HEAD
and their duplicates often encode measured deltas. This repo visibly
extracted layered input, pathfinding, and translatable strings from
pharmasea, and the game still runs the local originals beside converters
to the upstream types it doesn't adopt. Three things shouldn't be called
lag there: library attachment is 2D pose composition, so it can't take 3D
held items; `prefabs.h` is a name-to-lambda registry rather than the
component bundles G-P17 asked for; and trigger volumes lack dwell and
cooldown. Pharmasea's migration audit, appended after much of this
review's source material, records those deltas properly and shows most
screens now on `imm::`, so it isn't a parallel-UI holdout anymore.
Cartographer's `component_index.h` overlaps seeded `EntityQuery`, but
frame-frozen lists and per-system counts keep it alive, and nobody
benchmarked deletion in a 235-plus-system game. Toasts and repeated font
loading are plain deletion there; the rest are small patches here followed
by migration.

Telemetry doesn't belong in this section. Cartographer and mailboy carry
near-identical 885-line copies with consent, install UUIDs, and batched
HTTPS JSON, and library telemetry can't do that job. Cartographer's
December entry already asks to fold in UUID, batched POST, three-state
consent, and native transport, so the fix is filed work with a working
donor. Sound captions, layered rebinding, editor guides, and the video
sink have the same status, with better evidence now than their entries
knew.

## Keep in the games

The verifier rejected several attractive candidates because the code
didn't contain the claimed mechanism. Endless has no BFS distance fields
or versioned flow cache; it scores neighbours greedily with pheromone tied
to bathrooms and med tents. Cartographer's daily expedition has no streak
maths, hanabi's disk cache is 1,267 lines of typed sessions rather than a
small bytes cache, mailboy's Python song file is a chart compiler, and
pharmasea's RNG was never the bit-portable engine its gaps file claimed,
since it uses `std::uniform_*_distribution` over pcg32. Those distinctions
matter. Extracting them would mean inventing new systems and calling it
deduplication.

Genre design should stay where it is, too. Endless economy and patron
needs, mailboy songs and grade thresholds, kart weapons and AI scoring,
puzzle node types and solvers, plant species and offline rates, and
prime's order table aren't frameworks waiting to happen. Chef's effect
system looks like one from a distance — hooks, target scopes, chains with
a depth cap — but every operation is a dish operation, the ordering tuple
encodes battle fairness, and the generic slice already shipped as
`EventQueue`. Cartographer keeps grading thresholds, wildlife, weather
recipes, journal, ranks, and tutorial order; wordproc keeps pagination,
tables, and revisions policy; pharmasea keeps drink algebra, customer
policy, explicit FSMs, and a day/night timer with rent living inside it.
Hanabi and floatinghotel keep sessions, git, and product vocabulary, and
palette-map pixel icons stay out because hanabi #475 already decided a
library icon catalogue is the wrong layer.

Other items are simply too thin today. Tool belts don't recur across this
catalogue, objectives watch two hardcoded peaks, balance sweeps hardcode
one hypothesis and deliberately run serially, and the node graph, ticker,
terrain ledger, and tile dirty chunks each have one consumer or a
twenty-line core. Dedicated server runners, document workspace policy,
ambience beds, and build profiling need a different label: pharmasea,
floatinghotel, and cartographer already considered them, so reopening
those decisions requires changed evidence rather than a fresh proposal.
Pharmasea's server verdict is explicit that the config and ops layer is
consumer code to copy in shape, not to import. Networking stays split as
already decided, with GNS transport in afterhours-online and Chef's
httplib server in Chef.

## Suggested order

1. Stop making new copies. Fix the app names, rebuild template on current
   library surface, then land the shared build file with backend
   selection, yyjson, version stamping, and the web smoke test.
2. Make tests isolated and typed. Env headers, private HOME, seeded
   order, and tiers come first, then the coroutine core with numeric
   assertions. Gate audit pairs naturally once runs can't contaminate each
   other.
3. Ship save data before save screens, on top of file groups. World
   serialization can follow in the same area, since slots need a payload
   story and the migration envelope is already filed.
4. Take the cheap deltas together: strict CLI, navigation stack, weighted
   pick, redaction, translation fallback, console input, and session
   reset before any gallery promotion.
5. Extract the large proven surfaces. Raster history and lasso can move
   before the full canvas, anchored ranges should precede gap-buffer
   storage, and the command catalog can run in parallel with hanabi as
   donor and wordproc as the migration test.
6. Move content tooling when art work is active. The model kit is ready
   now; audio synthesis, atlases, glyph audit, capture tours, and Steam
   packaging are best done beside a real release.
7. Wait for a second consumer on item 16. Babble and SFX are the exception
   worth allowing early, because both donors are clean and tested.

## Unverified

Nobody built the projects or attempted a pin bump for this review, so
migration costs come from reading Makefiles and headers. Template's likely
yyjson link failure, Chef's Windows branch and coverage pipeline, and
hanabi's large bump are all read rather than observed, and bumps that size
can hide real breakage. Pumpkin's diverged fork wasn't diffed, wm was
changing while reviewers read it, and December PR numbers may have merged
or closed since the synthesis warned that status hadn't been re-grepped
item by item.

Coverage isn't complete either. Reviewers sampled cartographer's scripts,
wm's roughly 180 screens, and thousands of lines of endless and puzzle
draw code, and hanabi's 14,155-line gaps file was searched by candidate
keyword and read around hits rather than line by line, so unusual
vocabulary could still hide a micro-entry. Exact-modifier chord
specificity, bounded scrolling for very long menus, component-index
performance, pumpkin's two-client runner fit, Chef's passing test count,
and the actual Prime Pressure save directory all remain open checks. Touch
and mobile, Steam achievements and cloud saves, localization workflow,
and tutorial content beyond filed anchored tips got no real coverage from
anyone, so their absence here isn't evidence that nothing is duplicated
there. Line counts that weren't re-measured should be treated as
approximate, since the verifier found enough wrong mechanisms and sizes
that precision would be misleading.

The short version is that afterhours doesn't need another broad feature
sweep. It needs its build and test scaffolding in one place, a save layer
games can adopt without accepting its art, and a few large mechanisms
lifted from the games that already proved them. Deleting template's old
copies is part of that work, because otherwise the library will keep
growing while every new game starts by copying the parts it already has.


# Profiling

Build every translation unit with `AFTERHOURS_ENABLE_PROFILING=1`, default 0.
Include `src/plugins/profiling.h`, own a `profiling::Collector`, check `start()` and
call `end_frame()` once after the complete application frame. `end_frame(ms)` accepts
milliseconds in the collector's clock, not simulation dt. Multiple managers can contribute.

## Which clock

`Options::clock` is `ClockKind::Wall` by default: what a person waits through, present
and GPU included. `ClockKind::ThreadCpu` is the CPU this thread was actually given, so
being descheduled costs nothing and a neighbour's build cannot move the reading — the
clock to put a threshold on, because the same fixture can read 4.5ms in its best wall
bucket and 10.6ms at its median on a contended laptop. Systems, zones, and `end_frame()`
all follow the choice, two collectors in different clocks can record the same frame, and
only the clocks somebody subscribed for are read. `start()` returns false for thread CPU
where the platform has no such clock (it is `CLOCK_THREAD_CPUTIME_ID`, so macOS and Linux
today) rather than handing back wall numbers under a CPU name. `Snapshot::clock` and
`dump_profile --json`'s `"clock"` say which one a snapshot is in; a thread-CPU frame time
is CPU granted, so its fps is arithmetic on that and not a present rate, and GPU time is
not in it at all. `profiling::thread_cpu_seconds()` is the clock itself.

## Scoped zones

Any code can open a nested zone with
`AFTERHOURS_PROFILE_ZONE("name")` (or `profiling::ScopedZone zone{name};`),
optionally with a `SystemPhase`. The macro inherits the phase of whoever is
open, because text wrapping is update work when layout calls it and render
work when the renderer does; `ScopedZone` keeps the phase it was given. At
destruction the zone's milliseconds are delivered to every subscribed
`Collector` in that collector's clock, exactly like a system sample. Scopes
nest the way C++ scopes do and are expected to: a row carries `parent` and
`depth`, an inclusive `total_ms`, and `self_total_ms` with every scope opened
inside it taken back out, so self sums to the scoped work and total does not.
The same zone under two parents is two rows. With no collector recording a
zone is one thread-local test, and with profiling compiled out the macro and
class are inert no-ops, so zone calls need no `#if` at their call sites.
`AFTERHOURS_PROFILE_COUNTER` already covers spot values; zones are for whole
blocks of work.

The library places its own, because a consumer who wants to know whether a
frame went on layout or on text has nowhere to put one: `ui.layout` with
`prepare`, `standalone`, `parents`, `children`, `violations`, `relative`,
and `bounds` inside it (`ui.layout.subtree` for a scoped re-layout),
`ui.text_measure`, `ui.text_wrap`, `ui.hit_resolution`, and
`ui.render_command_build` and `ui.render_draw` in both renderers.
`ui.text_measure` is a cache miss only — a zone around a hash lookup would
cost more than the lookup and call the collector's own map text measurement —
so its calls are misses and the cache's hit rate stays the other number.
`ui.text_wrap` is the one wrapping primitive, so memo hits never reach it.
The immediate renderer's command build is its sort and the paints prepared
against it, since its commands were queued one widget at a time while the app
built its UI; the batched renderer builds a real buffer and its row says so.
Recording is not free where a zone is small and frequent: a text-heavy frame
opens a scope per wrap and per measure miss, each a clock read and a map
lookup, so compare a recording run with a recording run.

## Collection contract

- Collector and managers share a thread. Up to eight thread-local subscriptions can
  coexist without replacing `SystemManager::set_profile_hook`. Collectors cannot move/copy.
- `stop()` retains completed data and discards pending samples; `reset()` clears data
  while preserving recording state. Stop/reset from a system callback is supported.
- `Options` bounds history at 600 frames, system/phase entries at 256 and counters at 32
  by default. Overflow appears in `Snapshot::dropped_system_samples`. Warm recording
  reuses storage; system histories allocate on first appearance.
- Recent/overall averages include zero for skipped systems and combine repeated calls
  per frame. Recent uses retained history, overall uses completed frames since reset.
  Snapshots exclude unfinished work. Inclusive totals overlap by construction; sum
  `self_total_ms`, never `total_ms`. FPS/percentiles use recent history.
- macOS process CPU/RAM sample at most twice a second. 100% CPU means one core.
  Unsupported/initial samples are empty optionals; `sample_process=false` disables probes.
- `AFTERHOURS_PROFILE_COUNTER(collector, "Queue", "jobs", expression)` avoids evaluating
  the expression when stopped/compiled out. Direct arguments obey normal C++ evaluation.

## Display

Include `src/plugins/ui/profiler.h`; call
`ui::imm::profiler_panel(context, parent, collector, state, options, config)` with
persistent `ProfilerState`. Start/stop controls recording; pause/resume freezes only
the view. Hiding the panel does not stop recording. The chart supports inspecting a
frozen frame interval. Tables show recent/overall average and latest completed frame.

`ProfilerOptions` controls sections, row count, font size and refresh cap. Defaults
are 18px, six rows, and every rendered frame. `refresh_hz=120` caps refreshes, while
0 refreshes each frame. Neither changes collection or process-probe frequency.
`profiler_view` accepts a caller-owned snapshot for another collector. Full system
names remain in snapshots/E2E even when abbreviated on screen.

With profiling compiled out, its storage, instrumentation, observers, counter
expressions and UI are absent. Independent application hooks remain available.
WM records with `make run`, starts hidden, and toggles with F3; `ENABLE_PROFILING=0`
compiles it out.

## E2E and benchmarks

`src/plugins/e2e_testing/perf_commands.h` adapts the collector. Custom providers can
supply optional FPS, p99 and top entries through `set_provider(...)`; explicitly call
`register_perf_commands(sm)`. Commands are `dump_profile [count]`,
`dump_profile --json`, `reset_profile`, `expect_fps_above <fps>` and
`expect_p99_below <ms>`. `--json` logs one single-line JSON object with the
full builtin-collector snapshot (frames, fps, percentiles, per-system
mean/average/recent/peak/last/calls, counters) for machine consumers; a
snapshot-diff tool is deliberately deferred. `reset_profile` clears
frames/systems/counters while recording continues, so the next dump covers
only the window after it. Missing metrics must stay unavailable.
`tools/sample_to_collapsed.py` converts macOS sample output.

`profiling::snapshot_to_collapsed(snapshot)` serializes a snapshot to
folded-stack lines (`frame;<phase>;[<parent>;]<system> <self_ms>`, aggregated
and sorted by stack) for flamegraph.pl. Self time, or a flamegraph counts a
zone once as itself and again inside its system; a hand-built snapshot with
totals and no self times keeps the old reading. A sample names who opened it,
not the whole chain, so a zone inside a zone inside a system folds under its
zone. Zero weights are omitted.

```sh
nice -n 10 make -C tests -j2 profiling-benchmark
nice -n 10 make -C tests -j2 profiling-render-benchmark PROFILING_FONT=/path/to/font.ttf
```

The layout benchmark excludes drawing. The renderer benchmark uses Raylib and waits
for GPU completion. Optional arguments select frame count, font and refresh cap;
see [measurements](profiling-measurements.md) for the exact runs and limits.

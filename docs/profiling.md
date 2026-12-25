# Profiling

Build every translation unit with `AFTERHOURS_ENABLE_PROFILING=1`, default 0.
Include `src/plugins/profiling.h`, own a `profiling::Collector`, check `start()` and
call `end_frame()` once after the complete application frame. `end_frame(ms)` accepts
milliseconds in the collector's clock, not simulation dt. Multiple managers can contribute.

## Which clock

`Options::clock`: `Wall` (default; present/GPU included) or `ThreadCpu`
(CPU granted this thread; descheduling free, so use it for thresholds).
Systems, zones, and `end_frame()` follow it; collectors in different clocks
can share a frame, and only subscribed clocks are read. `start()` returns
false for thread CPU without `CLOCK_THREAD_CPUTIME_ID` (macOS/Linux today).
`Snapshot::clock` / JSON `"clock"` name it; thread-CPU fps is not a present
rate and excludes GPU. `profiling::thread_cpu_seconds()` is the clock.

## Scoped zones

`AFTERHOURS_PROFILE_ZONE("name")` inherits the open phase; `ScopedZone` keeps
its given phase. Rows carry `parent`, `depth`, inclusive `total_ms`, and
`self_total_ms`; same zone under two parents is two rows. No collector: one
thread-local test. Compiled out: no-ops, no `#if` needed.

Library zones: `ui.layout` (`prepare`, `standalone`, `parents`, `children`,
`violations`, `relative`, `bounds`; `ui.layout.subtree` scoped),
`ui.text_measure` (cache misses only), `ui.text_wrap` (memo hits excluded),
`ui.hit_resolution`, `ui.render_command_build`, `ui.render_draw` (immediate
build is its sort/prepared paints; batched builds a buffer). Recording small
frequent zones costs a clock read and map lookup each: compare recording runs
with recording runs.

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

# Soak and latency probes

Budgets on a young process can't see a leak, and a wall-clock frame time on a
shared machine mostly measures the neighbours. These opt-in headers carry
hanabi's slope and event-to-ink instruments instead, while each game keeps
its own scenes, capture, and counters.

## Slope, not level

`trend.h` fits a Theil-Sen line, the median of every pairwise slope, so one
bucket that faults in a page doesn't move the verdict. Two points degrade to
the plain two-point delta and say so, and fewer than two is unmeasured rather
than flat.

`soak_probe.h` samples buckets past a warm-up stated in frames and gates
resident size and thread CPU time per frame. Caller metrics cover whatever
the scene actually leaks:

```cpp
#include <afterhours/src/plugins/soak_probe.h>

afterhours::soak::Probe probe;
probe.add_metric("heap blocks", "", 1000.0, [] { return live_blocks(); });
probe.add_metric("entities", "", 25.0,
                 [] { return double(EntityHelper::get_entities().size()); });
for (int frame = 0; frame < 2000; ++frame) {
  run_scene(frame);   // scroll, switch tabs, open the picker
  probe.end_frame();
}
probe.finish();
const auto verdict = probe.verdict();
std::fputs(afterhours::soak::format_verdict(verdict).c_str(), stdout);
return verdict.exit_code();
```

Budgets are growth per 1000 frames, and the tight ones belong beside the run
that measured them. Hanabi's soak gate sits at 512 KB of RSS and 1000 heap
blocks per 1000 frames, against worst clean samples of 243 KB and 16 blocks
and a planted leak at 2880 KB and 9996 blocks. Report-only rows can't pass a
run by themselves, and a run where nothing gated got measured comes back
`INCONCLUSIVE` with exit code 2. Resident size reads only on macOS today, the
same as `process_metrics.h` always did; elsewhere that row says not measured
instead of printing a reassuring zero.

## Thread CPU time

`profiling::thread_cpu_seconds()` counts only CPU the calling thread was
given, so being descheduled costs nothing. The collector keeps it as a real
delta in `Snapshot::thread_cpu_seconds`, accumulated across stop and start
and cleared by `reset()`. Wall clock stays in the snapshot too, because the
gap between the two is what says the box was busy.

## Event to ink

`latency_probe.h` associates an input event with the first ink it actually
painted. The project owns capture and the outcome predicate:

```cpp
#include <afterhours/src/plugins/latency_probe.h>

afterhours::latency::Probe latency;
if (auto refusal = latency.arm("submit", Outcome::TextAppears, "sent", false))
  fail(*refusal);
// present once for the baseline, then:
latency.event_queued(event_time_us);
queue_the_gesture();
latency.input_delivered();
// after every present while needs_probe():
latency.presented(capture_luma(), now_us(), probe_us,
                  [&](const Watch &w) { return visible(w.target); });
```

Three refusals do most of the work. The comparison basis is the immediately
preceding frame, never the pre-event baseline, because a baseline difference
carries a caret blink or a hover forever and lets an outcome-only frame
settle out of paint it never produced. Ink has to move the way the outcome
claims, so a caret appearing can't settle a disappearance. A flat baseline,
a missing previous frame, or a target that was already present fails the
watch outright. Readings carry frames and microseconds from queue entry to
confirmed ink, and `unresolved_reason` names which half never arrived.

What doesn't move here is hanabi's heap walk, GPU accounting, atlas probe,
entity census, capture tickets, and e2e commands. Those are scene code, and
`add_metric` plus the predicate are where they plug back in.

#pragma once

// profile_start / _stop / _report / _export for a terminal console, over a
// profiling::Collector. The E2E dump_profile command answers a script; this
// answers the person sitting in the game wondering where the frame went.
// Opt-in like everything here: nothing registers itself, and without
// AFTERHOURS_ENABLE_PROFILING the commands say so instead of reporting an
// empty profile as a fast one.

#include <filesystem>
#include <format>
#include <fstream>
#include <string>

#include "../profiling.h"
#include "console.h"

namespace afterhours::terminal {

inline std::string profile_report(const profiling::Snapshot &snapshot,
                                  size_t count = 20) {
  std::string out = std::format(
      "{} frames, {:.1f} fps, avg {:.2f}ms p50 {:.2f} p95 {:.2f} p99 {:.2f}",
      snapshot.frames, snapshot.fps, snapshot.average_frame_ms,
      snapshot.p50_ms, snapshot.p95_ms, snapshot.p99_ms);
  if (snapshot.dropped_system_samples)
    out += std::format("\n{} system samples dropped at the cap",
                       snapshot.dropped_system_samples);
  size_t shown = 0;
  for (const auto &sample : snapshot.systems) {
    if (count && shown++ >= count)
      break;
    out += std::format("\n  {:.3f}ms/frame  {} [{}] ({} calls, {} entities, "
                       "last {:.3f})",
                       sample.average_frame_ms, sample.name,
                       profiling::phase_name(sample.phase), sample.calls,
                       sample.entity_count, sample.last_frame_ms);
  }
  for (const auto &counter : snapshot.counters)
    out += std::format("\n  {} = {:.3f} {}", counter.name, counter.value,
                       counter.unit);
  return out;
}

inline bool register_profiling_commands(
    Console &console,
    profiling::Collector &collector = profiling::default_collector()) {
  bool ok = true;
  ok &= console.add_command(
      {"profile_start", "Start collecting a profile",
       [&collector](Arguments args) -> Result {
         if (!args.empty())
           return {"Usage: profile_start", false};
         if (!profiling::available)
           return {"profiling is not compiled in "
                   "(-DAFTERHOURS_ENABLE_PROFILING=1)",
                   false};
         if (collector.recording())
           return {"already profiling"};
         collector.reset();
         return collector.start() ? Result{"profiling"}
                                  : Result{"could not start profiling", false};
       }});
  ok &= console.add_command(
      {"profile_stop", "Stop collecting, keeping what was collected",
       [&collector](Arguments args) -> Result {
         if (!args.empty())
           return {"Usage: profile_stop", false};
         if (!collector.recording())
           return {"not profiling", false};
         collector.stop();
         return {std::format("stopped after {} frames",
                             collector.snapshot().frames)};
       }});
  ok &= console.add_command(
      {"profile_report", "Show the collected profile",
       [&collector](Arguments args) -> Result {
         if (args.size() > 1)
           return {"Usage: profile_report [systems]", false};
         const auto count = args.get<int>(0, 20);
         if (!count || *count < 0)
           return {"profile_report: systems must be a count", false};
         const auto snapshot = collector.snapshot();
         if (!snapshot.frames)
           return {"no frames recorded; profile_start first", false};
         return {profile_report(snapshot, static_cast<size_t>(*count))};
       },
       {},
       {},
       "profile_report [systems]"});
  ok &= console.add_command(
      {"profile_export", "Write a collapsed profile for a flamegraph viewer",
       [&collector](Arguments args) -> Result {
         if (args.size() != 1)
           return {"Usage: profile_export <path>", false};
         const auto snapshot = collector.snapshot();
         if (!snapshot.frames)
           return {"no frames recorded; profile_start first", false};
         const std::string collapsed =
             profiling::snapshot_to_collapsed(snapshot);
         if (collapsed.empty())
           return {"frames recorded but no system took measurable time; "
                   "nothing to export",
                   false};
         const std::filesystem::path path(args[0]);
         std::error_code ec;
         if (!path.parent_path().empty())
           std::filesystem::create_directories(path.parent_path(), ec);
         std::ofstream out(path, std::ios::binary | std::ios::trunc);
         out << collapsed;
         out.close();
         if (!out)
           return {"could not write " + path.string(), false};
         return {std::format("wrote {} ({} frames)", path.string(),
                             snapshot.frames)};
       },
       {},
       {},
       "profile_export <path>"});
  return ok;
}

} // namespace afterhours::terminal

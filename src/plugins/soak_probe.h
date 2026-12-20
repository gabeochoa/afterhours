#pragma once

#include <cmath>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "process_metrics.h"
#include "trend.h"

namespace afterhours::soak {

enum class Status { Pass, Fail, Inconclusive, NotMeasured, ReportOnly };

struct Row {
  std::string name;
  std::string unit;
  trend::Trend trend;
  std::optional<double> budget_per_1k;
  Status status = Status::Inconclusive;
  std::string reason;
};

struct Verdict {
  Status status = Status::Inconclusive;
  std::vector<Row> rows;
  long frames = 0;
  long warm_frames = 0;

  int exit_code() const {
    if (status == Status::Fail)
      return 1;
    return status == Status::Pass ? 0 : 2;
  }
};

inline Row judge(std::string name, std::string unit,
                 const std::vector<trend::Point> &points,
                 std::optional<double> budget_per_1k, long warm_frames,
                 bool unavailable_is_inconclusive = true) {
  Row row;
  row.name = std::move(name);
  row.unit = std::move(unit);
  row.budget_per_1k = budget_per_1k;
  std::vector<trend::Point> fit;
  for (const auto &point : points)
    if (point.x > static_cast<double>(warm_frames) && std::isfinite(point.y))
      fit.push_back(point);
  row.trend = trend::theil_sen(fit);
  if (!row.trend.valid) {
    row.status = unavailable_is_inconclusive ? Status::Inconclusive
                                              : Status::NotMeasured;
    row.reason = points.empty()
                     ? "no reading ever came back"
                     : "fewer than two buckets landed past the warm-up";
    return row;
  }
  if (!budget_per_1k) {
    row.status = Status::ReportOnly;
    return row;
  }
  row.status = row.trend.per_1k > *budget_per_1k ? Status::Fail : Status::Pass;
  return row;
}

struct Options {
  long bucket_frames = 250;
  long warm_frames = 500; // stated in frames, so the bucket knob can't move it
  bool sample_process = true;
  std::optional<double> resident_mb_per_1k = 2.0;
  std::optional<double> cpu_ms_per_1k = 0.5;
};

// Call end_frame() once per presented frame. Caller metrics go in with
// add_metric(): heap blocks, entities, GPU bytes, whatever the scene leaks.
class Probe {
public:
  explicit Probe(Options options = {}) : options(options) {
    if (this->options.bucket_frames <= 0)
      this->options.bucket_frames = 250;
    if (this->options.warm_frames < 0)
      this->options.warm_frames = 0;
    cpu_baseline = profiling::thread_cpu_seconds();
  }

  bool add_metric(std::string name, std::string unit,
                  std::optional<double> budget_per_1k,
                  std::function<double()> read) {
    if (frames > 0 || !read || name.empty())
      return false;
    for (const auto &metric : metrics)
      if (metric.name == name)
        return false;
    metrics.push_back({std::move(name), std::move(unit), budget_per_1k,
                       std::move(read), {}});
    return true;
  }

  void end_frame() {
    ++frames;
    if (frames % options.bucket_frames == 0)
      sample();
  }

  // A trailing partial bucket still holds a real reading, so it counts.
  void finish() {
    if (frames > 0 && frames != last_sample_frame)
      sample();
  }

  long frame_count() const { return frames; }

  Verdict verdict() const {
    Verdict result;
    result.frames = frames;
    result.warm_frames = options.warm_frames;
    if (options.sample_process) {
      result.rows.push_back(judge("RSS", "MB", resident,
                                  options.resident_mb_per_1k,
                                  options.warm_frames, false));
      result.rows.push_back(judge("cpu time", "ms", cpu_ms,
                                  options.cpu_ms_per_1k, options.warm_frames,
                                  false));
    }
    for (const auto &metric : metrics)
      result.rows.push_back(judge(metric.name, metric.unit, metric.points,
                                  metric.budget_per_1k, options.warm_frames));

    bool failed = false, inconclusive = false, measured = false;
    for (const auto &row : result.rows) {
      failed |= row.status == Status::Fail;
      inconclusive |= row.status == Status::Inconclusive;
      measured |= row.status == Status::Pass || row.status == Status::Fail;
    }
    // Nothing gated got measured, so this run can't pass.
    result.status = failed     ? Status::Fail
                    : inconclusive || !measured ? Status::Inconclusive
                                                : Status::Pass;
    return result;
  }

private:
  struct Metric {
    std::string name;
    std::string unit;
    std::optional<double> budget_per_1k;
    std::function<double()> read;
    std::vector<trend::Point> points;
  };

  Options options;
  std::vector<Metric> metrics;
  std::vector<trend::Point> resident;
  std::vector<trend::Point> cpu_ms;
  std::optional<double> cpu_baseline;
  long frames = 0;
  long last_sample_frame = 0;

  void sample() {
    const long span = frames - last_sample_frame;
    if (options.sample_process) {
      if (const auto mb = profiling::process_metrics().resident_mb)
        resident.push_back({static_cast<double>(frames), *mb});
      const auto now = profiling::thread_cpu_seconds();
      if (now && cpu_baseline && span > 0)
        cpu_ms.push_back({static_cast<double>(frames),
                          (*now - *cpu_baseline) * 1000 /
                              static_cast<double>(span)});
      if (now)
        cpu_baseline = now;
    }
    for (auto &metric : metrics)
      metric.points.push_back({static_cast<double>(frames), metric.read()});
    last_sample_frame = frames;
  }
};

inline std::string format_verdict(const Verdict &verdict) {
  std::string out = std::format(
      "[soak] slope past frame {}, over {} frames. Theil-Sen medians, so "
      "one bad bucket can't move a row.\n",
      verdict.warm_frames, verdict.frames);
  for (const auto &row : verdict.rows) {
    if (!row.trend.valid) {
      out += std::format("[soak]   {:<12} not measured: {}\n", row.name,
                         row.reason);
      continue;
    }
    const char *label = row.status == Status::Fail        ? "FAIL"
                        : row.status == Status::ReportOnly ? "report-only"
                                                           : "ok";
    out += std::format(
        "[soak]   {:<12} {:+11.1f} {:<4} per 1000f  budget {}  rising {}  "
        "{} buckets{}  {}\n",
        row.name, row.trend.per_1k, row.unit,
        row.budget_per_1k ? std::format("{:.1f}", *row.budget_per_1k) : "-",
        row.trend.points >= 3 ? std::format("{:.2f}", row.trend.rising) : "-",
        row.trend.points, row.trend.degraded ? " (two-point delta)" : "",
        label);
  }
  out += verdict.status == Status::Pass   ? "[soak] PASS\n"
         : verdict.status == Status::Fail ? "[soak] FAIL\n"
                                          : "[soak] INCONCLUSIVE\n";
  return out;
}

} // namespace afterhours::soak

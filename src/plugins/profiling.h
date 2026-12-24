#pragma once

#include "../core/system.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#if AFTERHOURS_ENABLE_PROFILING
#include "process_metrics.h"
#endif

namespace afterhours::profiling {

inline constexpr bool available = AFTERHOURS_ENABLE_PROFILING != 0;
struct Options {
    std::size_t history = 600;
    std::size_t max_systems = 256;
    std::size_t max_counters = 32;
    bool sample_process = true;
    double spike_threshold_ms = 0;
    std::size_t spike_capacity = 4;
};
// A zone by name and phase, since the same name can run in two phases.
struct ZoneRef {
    std::string name;
    SystemPhase phase = SystemPhase::Update;
    bool operator==(const ZoneRef &) const = default;
};
struct SystemSample {
    std::string name;
    SystemPhase phase = SystemPhase::Update;
    // Who enclosed it, outermost first, and the immediate one by name
    // for a renderer that only wants an indent. Toss's old profiler
    // nested systems under the frame and let you fold branches; a flat
    // sorted table is fine for finding a hot system and useless for
    // saying whose cost it is. The whole chain matters, not just the
    // parent: "leaf" under A>X and under B>X are two rows here, where
    // a parent name alone merges them into one.
    std::vector<ZoneRef> enclosing;
    std::string parent;
    int depth = 0;
    double total_ms = 0;
    double last_frame_ms = 0;
    double average_frame_ms = 0;
    double recent_average_frame_ms = 0;
    double peak_frame_ms = 0;
    std::uint64_t calls = 0;
    int entity_count = 0;
    std::vector<double> frame_history;
    double mean_ms() const { return calls ? total_ms / static_cast<double>(calls) : 0; }
};
struct Counter { std::string name, unit; double value = 0; };
struct Spike {
    std::uint64_t frame = 0;
    double frame_ms = 0;
    std::vector<SystemSample> systems;
};
struct Snapshot {
    std::vector<double> frame_ms;
    std::vector<Spike> spikes;
    std::vector<SystemSample> systems;
    std::vector<Counter> counters;
    std::uint64_t frames = 0;
    std::uint64_t dropped_system_samples = 0;
    double fps = 0, average_frame_ms = 0, p50_ms = 0, p95_ms = 0, p99_ms = 0;
    std::optional<double> cpu_percent, resident_mb;
};


inline Snapshot select_frames(const Snapshot &source, std::size_t first, std::size_t last) {
    Snapshot result;
    if (source.frame_ms.empty()) return result;
    first = std::min(first, source.frame_ms.size() - 1);
    last = std::min(last, source.frame_ms.size() - 1);
    if (first > last) std::swap(first, last);
    const auto count = last - first + 1;
    result.frames = source.frames - source.frame_ms.size() + last + 1;
    result.frame_ms.assign(source.frame_ms.begin() + first, source.frame_ms.begin() + last + 1);
    double total = 0;
    for (const auto ms : result.frame_ms) total += ms;
    result.average_frame_ms = total / static_cast<double>(count);
    result.fps = total > 0 ? 1000. * static_cast<double>(count) / total : 0;
    auto sorted = result.frame_ms;
    std::sort(sorted.begin(), sorted.end());
    const auto percentile = [&](double p) { return sorted[static_cast<std::size_t>(std::ceil(p * count)) - 1]; };
    result.p50_ms = percentile(.5);
    result.p95_ms = percentile(.95);
    result.p99_ms = percentile(.99);
    for (const auto &sample : source.systems) {
        if (sample.frame_history.size() != source.frame_ms.size()) continue;
        SystemSample selected;
        selected.name = sample.name;
        selected.phase = sample.phase;
        selected.enclosing = sample.enclosing;
        selected.parent = sample.parent;
        selected.depth = sample.depth;
        for (auto i = first; i <= last; ++i) {
            selected.total_ms += sample.frame_history[i];
            selected.peak_frame_ms = std::max(selected.peak_frame_ms, sample.frame_history[i]);
        }
        selected.average_frame_ms = selected.recent_average_frame_ms = selected.total_ms / static_cast<double>(count);
        selected.last_frame_ms = sample.frame_history[last];
        selected.entity_count = sample.entity_count;
        result.systems.push_back(std::move(selected));
    }
    return result;
}

inline std::string_view phase_name(SystemPhase phase) {
    switch (phase) {
        case SystemPhase::Update: return "Update";
        case SystemPhase::FixedUpdate: return "FixedUpdate";
        case SystemPhase::Render: return "Render";
    }
    return "Update";
}

struct ProfileNode {
    SystemSample sample;
    std::vector<ProfileNode> children;
};

// The tree a renderer can fold, roots and children dearest first.
// Totals stay inclusive, which is what a tree wants and exactly what a
// flat sum must not do. A row whose parent didn't survive -- capacity,
// a hand-built snapshot, a selection that filtered it -- becomes a root
// rather than disappearing, since losing a cost is worse than showing
// it at the wrong indent.
inline std::vector<ProfileNode> build_tree(const Snapshot &snapshot) {
    const auto identity = [](const std::vector<ZoneRef> &chain,
                             const ZoneRef *leaf = nullptr) {
        std::string key;
        const auto add = [&](const ZoneRef &zone) {
            key += std::to_string(static_cast<int>(zone.phase));
            key += ':';
            key += zone.name;
            key += '\x1f';
        };
        for (const auto &zone : chain) add(zone);
        if (leaf) add(*leaf);
        return key;
    };
    std::map<std::string, std::size_t> at;
    for (std::size_t i = 0; i < snapshot.systems.size(); ++i) {
        const auto &sample = snapshot.systems[i];
        const ZoneRef leaf{sample.name, sample.phase};
        at.emplace(identity(sample.enclosing, &leaf), i);
    }
    std::vector<std::vector<std::size_t>> children(snapshot.systems.size());
    std::vector<std::size_t> roots;
    for (std::size_t i = 0; i < snapshot.systems.size(); ++i) {
        const auto &sample = snapshot.systems[i];
        auto parent = sample.enclosing.empty()
                          ? at.end()
                          : at.find(identity(sample.enclosing));
        if (parent == at.end() || parent->second == i) roots.push_back(i);
        else children[parent->second].push_back(i);
    }
    const std::function<ProfileNode(std::size_t)> build =
        [&](std::size_t i) {
            ProfileNode node{snapshot.systems[i], {}};
            auto kids = children[i];
            std::sort(kids.begin(), kids.end(), [&](std::size_t a, std::size_t b) {
                return snapshot.systems[a].total_ms > snapshot.systems[b].total_ms;
            });
            for (const std::size_t kid : kids) node.children.push_back(build(kid));
            return node;
        };
    std::sort(roots.begin(), roots.end(), [&](std::size_t a, std::size_t b) {
        return snapshot.systems[a].total_ms > snapshot.systems[b].total_ms;
    });
    std::vector<ProfileNode> out;
    for (const std::size_t root : roots) out.push_back(build(root));
    return out;
}

inline std::string snapshot_to_collapsed(const Snapshot &snapshot) {
    std::map<std::string, double> totals;
    const auto clean = [](std::string name) {
        for (char &c : name)
            if (c == ';' || c == '\n' || c == '\r') c = '_';
        return name;
    };
    for (const auto &sample : snapshot.systems) {
        // The whole chain, so a flamegraph puts a leaf under the branch
        // it actually ran in. These stay inclusive totals, as they were:
        // self time is #670's, and inventing it twice would help nobody.
        std::string stack = "frame;" + std::string(phase_name(sample.phase));
        for (const auto &zone : sample.enclosing) stack += ";" + clean(zone.name);
        totals[stack + ";" + clean(sample.name)] += sample.total_ms;
    }
    std::string out;
    for (const auto &[stack, ms] : totals) {
        if (!std::isfinite(ms) || ms <= 0) continue;
        out += std::format("{} {:.3f}\n", stack, ms);
    }
    return out;
}

class Collector {
 public:
    explicit Collector(Options options = {})
#if AFTERHOURS_ENABLE_PROFILING
        : options_(options), history_(std::max(std::size_t{1}, options.history))
#endif
    {
#if !AFTERHOURS_ENABLE_PROFILING
        (void)options;
#endif
    }
    ~Collector() { stop(); }
    Collector(const Collector &) = delete;
    Collector &operator=(const Collector &) = delete;
    bool start() {
#if AFTERHOURS_ENABLE_PROFILING
        if (token_) return true;
        token_ = detail::subscribe(this, [](void *context, const detail::Sample &sample) {
            static_cast<Collector *>(context)->record(sample);
        });
        frame_start_ = detail::Clock::now();
        return token_ != 0;
#else
        return false;
#endif
    }
    void stop() {
#if AFTERHOURS_ENABLE_PROFILING
        if (!token_) return;
        detail::unsubscribe(token_);
        token_ = 0;
        for (auto &[key, value] : systems_) {
            value.frame_ms = 0;
            value.frame_calls = 0;
        }
#endif
    }
    bool recording() const {
#if AFTERHOURS_ENABLE_PROFILING
        return token_ != 0;
#else
        return false;
#endif
    }
    void set_spike_threshold_ms(double ms) {
#if AFTERHOURS_ENABLE_PROFILING
        options_.spike_threshold_ms = ms > 0 && std::isfinite(ms) ? ms : 0;
#else
        (void)ms;
#endif
    }
    std::vector<Spike> spikes() const {
#if AFTERHOURS_ENABLE_PROFILING
        return spikes_;
#else
        return {};
#endif
    }
    void reset() {
#if AFTERHOURS_ENABLE_PROFILING
        const bool restart = recording();
        stop();
        systems_.clear();
        counters_.clear();
        spikes_.clear();
        frames_ = dropped_ = 0;
        last_process_ = {};
        cpu_percent_.reset();
        resident_mb_.reset();
        process_time_ = {};
        if (restart) start();
#endif
    }
    void end_frame() {
#if AFTERHOURS_ENABLE_PROFILING
        if (!recording()) return;
        const auto now = detail::Clock::now();
        end_frame(std::chrono::duration<double, std::milli>(now - frame_start_).count());
        frame_start_ = now;
#endif
    }
    void end_frame(double elapsed_ms) {
#if AFTERHOURS_ENABLE_PROFILING
        if (!recording() || !std::isfinite(elapsed_ms) || elapsed_ms < 0) return;
        const auto frame_index = frames_ % history_.size();
        history_[frame_index] = elapsed_ms;
        ++frames_;
        sample_process();
        for (auto &[key, value] : systems_) {
            value.sample.last_frame_ms = std::exchange(value.frame_ms, 0);
            value.recent_ms += value.sample.last_frame_ms - value.history[frame_index];
            value.history[frame_index] = value.sample.last_frame_ms;
            value.sample.total_ms += value.sample.last_frame_ms;
            value.sample.calls += std::exchange(value.frame_calls, 0);
            value.sample.entity_count = value.frame_entity_count;
        }
        if (options_.spike_threshold_ms > 0 && elapsed_ms > options_.spike_threshold_ms && options_.spike_capacity > 0) {
            Spike spike;
            spike.frame = frames_;
            spike.frame_ms = elapsed_ms;
            spike.systems.reserve(systems_.size());
            for (const auto &[key, value] : systems_)
                spike.systems.push_back(value.sample);
            spikes_.push_back(std::move(spike));
            if (spikes_.size() > options_.spike_capacity)
                spikes_.erase(spikes_.begin());
        }
#else
        (void)elapsed_ms;
#endif
    }
    bool counter(std::string_view name, std::string_view unit, double value) {
#if AFTERHOURS_ENABLE_PROFILING
        if (!recording() || !std::isfinite(value)) return false;
        for (auto &counter : counters_) {
            if (counter.name != name) continue;
            counter.unit = unit;
            counter.value = value;
            return true;
        }
        if (counters_.size() >= options_.max_counters) return false;
        counters_.push_back({std::string(name), std::string(unit), value});
        return true;
#else
        (void)name; (void)unit; (void)value;
        return false;
#endif
    }
    Snapshot snapshot(bool include_system_history = false) const {
        Snapshot result;
#if AFTERHOURS_ENABLE_PROFILING
        result.spikes = spikes_;
        result.cpu_percent = cpu_percent_;
        result.resident_mb = resident_mb_;
        result.frames = frames_;
        result.dropped_system_samples = dropped_;
        result.counters = counters_;
        const auto count = std::min<std::uint64_t>(frames_, history_.size());
        result.systems.reserve(systems_.size());
        for (const auto &[key, value] : systems_) {
            auto sample = value.sample;
            sample.recent_average_frame_ms = count ? std::max(0., value.recent_ms) / static_cast<double>(count) : 0;
            sample.average_frame_ms = frames_ ? sample.total_ms / static_cast<double>(frames_) : 0;
            if (include_system_history) {
                sample.frame_history.reserve(count);
                for (auto frame = frames_ - count; frame < frames_; ++frame)
                    sample.frame_history.push_back(value.history[frame % history_.size()]);
            }
            result.systems.push_back(std::move(sample));
        }
        std::sort(result.systems.begin(), result.systems.end(), [](const auto &a, const auto &b) {
            return a.recent_average_frame_ms > b.recent_average_frame_ms;
        });
        result.frame_ms.reserve(count);
        double total = 0;
        for (auto i = frames_ - count; i < frames_; ++i) {
            const double ms = history_[i % history_.size()];
            result.frame_ms.push_back(ms);
            total += ms;
        }
        if (count == 0) return result;
        result.average_frame_ms = total / static_cast<double>(count);
        result.fps = total > 0 ? 1000. * static_cast<double>(count) / total : 0;
        auto sorted = result.frame_ms;
        std::sort(sorted.begin(), sorted.end());
        auto percentile = [&](double p) { return sorted[static_cast<std::size_t>(std::ceil(p * count)) - 1]; };
        result.p50_ms = percentile(.50);
        result.p95_ms = percentile(.95);
        result.p99_ms = percentile(.99);
#endif
#if !AFTERHOURS_ENABLE_PROFILING
        (void)include_system_history;
#endif
        return result;
    }

 private:
#if AFTERHOURS_ENABLE_PROFILING
    struct Key {
        std::string name;
        SystemPhase phase;
        std::string chain;
    };
    struct KeyView { std::string_view name; SystemPhase phase; std::string_view chain; };
    struct Less {
        using is_transparent = void;
        bool operator()(const auto &a, const auto &b) const {
            if (a.name != b.name) return a.name < b.name;
            if (a.phase != b.phase) return a.phase < b.phase;
            return a.chain < b.chain;
        }
    };
    struct Accum {
        SystemSample sample;
        std::vector<double> history;
        double frame_ms = 0;
        double recent_ms = 0;
        std::uint64_t frame_calls = 0;
        int frame_entity_count = 0;
    };
    Options options_;
    std::vector<double> history_;
    std::map<Key, Accum, Less> systems_;
    std::vector<Counter> counters_;
    std::vector<Spike> spikes_;
    std::uint64_t token_ = 0, frames_ = 0, dropped_ = 0;
    detail::Clock::time_point frame_start_{};
    detail::Clock::time_point process_time_{};
    ProcessMetrics last_process_{};
    std::optional<double> cpu_percent_, resident_mb_;
    void sample_process() {
        if (!options_.sample_process) return;
        const auto now = detail::Clock::now();
        const double seconds = std::chrono::duration<double>(now - process_time_).count();
        if (seconds < .5) return;
        const auto current = process_metrics();
        resident_mb_ = current.resident_mb;
        if (current.cpu_seconds && last_process_.cpu_seconds)
            cpu_percent_ = 100 * (*current.cpu_seconds - *last_process_.cpu_seconds) / seconds;
        last_process_ = current;
        process_time_ = now;
    }
    void record(const detail::Sample &sample) {
        std::string chain;
        if (sample.enclosing)
            for (const auto &zone : *sample.enclosing) {
                chain += std::to_string(static_cast<int>(zone.phase));
                chain += ':';
                chain += zone.name;
                chain += '\x1f';
            }
        auto it = systems_.find(KeyView{sample.name, sample.phase, chain});
        if (it == systems_.end()) {
            if (systems_.size() >= options_.max_systems) { ++dropped_; return; }
            SystemSample fresh;
            fresh.name = sample.name;
            fresh.phase = sample.phase;
            fresh.parent = sample.parent;
            fresh.depth = sample.depth;
            if (sample.enclosing)
                for (const auto &zone : *sample.enclosing)
                    fresh.enclosing.push_back({zone.name, zone.phase});
            it = systems_.emplace(Key{std::string(sample.name), sample.phase, chain},
                                  Accum{std::move(fresh), std::vector<double>(history_.size())}).first;
        }
        auto &value = it->second;
        ++value.frame_calls;
        value.frame_ms += sample.ms;
        value.frame_entity_count = sample.entity_count;
    }
#endif
};

inline Collector &default_collector() {
    static thread_local Collector collector;
    return collector;
}

class ScopedZone {
 public:
#if AFTERHOURS_ENABLE_PROFILING
    explicit ScopedZone(std::string_view name, SystemPhase phase = SystemPhase::Update)
        : timing_(name, phase) {}
    ScopedZone(const ScopedZone &) = delete;
    ScopedZone &operator=(const ScopedZone &) = delete;
    ScopedZone(ScopedZone &&) = delete;
    ScopedZone &operator=(ScopedZone &&) = delete;
    ~ScopedZone() = default;
 private:
    detail::TimingScope timing_;
#else
    explicit ScopedZone(std::string_view, SystemPhase = SystemPhase::Update) {}
    ScopedZone(const ScopedZone &) = delete;
    ScopedZone &operator=(const ScopedZone &) = delete;
    ScopedZone(ScopedZone &&) = delete;
    ScopedZone &operator=(ScopedZone &&) = delete;
    ~ScopedZone() = default;
#endif
};

}

#if AFTERHOURS_ENABLE_PROFILING
#define AFTERHOURS_PROFILE_COUNTER(collector, name, unit, value) \
    do { if ((collector).recording()) (collector).counter(name, unit, value); } while (false)
#define AFTERHOURS_PROFILE_ZONE(name) \
    const auto afterhours_zone_##__LINE__ = ::afterhours::profiling::ScopedZone{name}
#else
#define AFTERHOURS_PROFILE_COUNTER(collector, name, unit, value) do {} while (false)
#define AFTERHOURS_PROFILE_ZONE(name) do {} while (false)
#endif

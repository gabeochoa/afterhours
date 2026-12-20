#pragma once

#include "../../config.h"
#include "../profiling.h"
#if AFTERHOURS_ENABLE_PROFILING
#include "line_chart.h"
#endif

namespace afterhours::ui::imm {

struct ProfilerOptions {
    bool show_chart = true;
    bool show_systems = true;
    bool show_counters = true;
    std::size_t max_rows = 6;
    double refresh_hz = 0;
    float font_size = 18;
};
struct ProfilerState {
#if AFTERHOURS_ENABLE_PROFILING
    bool paused = false;
    bool sort_by_overall = false;
    profiling::Snapshot snapshot;
    profiling::Snapshot selection_snapshot;
    std::optional<std::pair<std::size_t, std::size_t>> selection;
    RectangleType chart_rect{};
    EntityID chart_id = -1;
    std::size_t anchor = 0;
    bool selecting = false;
    bool mouse_was_down = false;
    profiling::detail::Clock::time_point refreshed{};
#endif
};

#if AFTERHOURS_ENABLE_PROFILING
void profiler_view(UIContextCore &ctx, EntityParent parent,
                   const profiling::Snapshot &snapshot,
                   ProfilerOptions options = {}, ComponentConfig config = {},
                   ProfilerState *interaction = nullptr);

inline void profiler_view(HasUIContext auto &ctx, EntityParent parent,
                          const profiling::Snapshot &snapshot,
                          ProfilerOptions options = {},
                          ComponentConfig config = {},
                          ProfilerState *interaction = nullptr) {
  profiler_view(ctx.core(), parent, snapshot, options, std::move(config),
                interaction);
}

void profiler_panel(UIContextCore &ctx, EntityParent parent,
                    profiling::Collector &collector, ProfilerState &state,
                    ProfilerOptions options = {}, ComponentConfig config = {});

inline void profiler_panel(HasUIContext auto &ctx, EntityParent parent,
                           profiling::Collector &collector,
                           ProfilerState &state, ProfilerOptions options = {},
                           ComponentConfig config = {}) {
  profiler_panel(ctx.core(), parent, collector, state, options,
                 std::move(config));
}
#else
inline void profiler_view(auto &, auto, const profiling::Snapshot &, ProfilerOptions = {}, auto... ) {}
inline void profiler_panel(auto &, auto, profiling::Collector &, ProfilerState &, ProfilerOptions = {}, auto... ) {}
#endif

}

#ifndef AH_COMPILED
#include "profiler_impl.h"
#endif

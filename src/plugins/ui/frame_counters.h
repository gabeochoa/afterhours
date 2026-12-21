#pragma once

#include <cstddef>

namespace afterhours {
namespace ui {

// The work one UI frame did, in widgets.
//
// Frame time on a shared machine is not portable, so "did this stay O(1) in
// the data?" wants a count -- and the count an app could reach was the
// entities left in the collection at the end, which is survivors: a widget
// built and discarded inside the frame cost real layout and allocation and
// was invisible to it. These are charged where the work happens.
//
//   built     init_component calls, so every widget a composite built and
//             any the frame then threw away. Raw entities are not built in
//             this sense: a dropdown's options and a toast appear below,
//             when they are laid out or drawn.
//   laid_out  nodes whose rect bounds autolayout computed, root included.
//             A second layout pass charges again and a scoped subtree pass
//             charges its subtree, because that is the work that ran.
//   drawn     widgets a renderer reached painting: hidden ones excluded in
//             both renderers, and a widget with nothing to paint excluded
//             too. The renderers differ where they really differ -- the
//             immediate one culls a widget entirely outside its clip and
//             the batched one collects it under a scissor, so a scrolled
//             list counts more drawn batched, which is true.
//
// Process-wide rather than on UIContext: AutoLayout is handed a root and a
// resolution and has no context to charge, and the imm registries already
// assume one context is built at a time on one thread. Two contexts in one
// frame share the count, and the second one's begin archives the first's.
//
// BeginUIContextManager resets these, archiving the frame that ended into
// last_frame_counters() -- a system that wants to gate on a frame runs after
// the next one has begun, so the archive is the readable one. A host driving
// build, layout and render by hand calls reset_frame_counters() itself.
// Whole-tree only: which subtree scales is the next question, and a name is
// optional and per call site, so it is not answered by counting harder here.
struct FrameCounters {
  std::size_t built = 0;
  std::size_t laid_out = 0;
  std::size_t drawn = 0;
};

namespace detail {
// Inline variables, not a function-local static: these are charged per
// widget, and a guard check per widget is the kind of cost a counter for
// measuring cost should not add.
inline FrameCounters current_counters;
inline FrameCounters archived_counters;
} // namespace detail

// The frame being built, since the last reset.
inline FrameCounters frame_counters() {
  return detail::current_counters;
}

// The last completed frame: what a gate in an app system reads.
inline FrameCounters last_frame_counters() {
  return detail::archived_counters;
}

inline void reset_frame_counters() {
  detail::archived_counters = detail::current_counters;
  detail::current_counters = FrameCounters{};
}

} // namespace ui
} // namespace afterhours

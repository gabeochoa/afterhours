#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <utility>
#include <vector>

#include "frame_loop.h"

#if defined(__APPLE__)
#include <dispatch/dispatch.h>
#endif

// OS memory pressure, delivered on the manager's thread.
//
// The design in one sentence: a platform source only enqueues a level
// and requests a frame, SystemManager::tick distributes each pending
// event once before any system runs, and handlers -- the app's caches
// and the library's own -- decide what their memory is worth.
// Polling RSS can't tell reclaimable cache from live state, and the
// library doesn't know which of an app's caches would thrash if they
// went, so nothing here clears anything by itself.
//
// macOS uses libdispatch's C API with a function handler rather than a
// block, following the rule appearance.h and reduced_motion.h already
// set: no .mm translation unit, and a plain C++ TU still links because
// libdispatch lives in libSystem. Other platforms say so through
// supported() instead of pretending a source exists, and simulate()
// works everywhere.
namespace afterhours::memory_pressure {

enum class Level { Normal, Warning, Critical };

using Handler = std::function<void(Level)>;
using SubscriptionId = uint64_t;

namespace detail {
struct State {
  std::mutex mutex;
  std::vector<std::pair<SubscriptionId, Handler>> handlers;
  std::vector<Level> pending;
  // tick() checks this before taking the mutex, so a frame with no
  // pressure event pays one relaxed atomic load.
  std::atomic<size_t> pending_count = 0;
  SubscriptionId next_id = 1;
  void *source = nullptr; // SourceContext*, Apple only
};
inline State &state() {
  static State s;
  return s;
}
inline void enqueue(Level level) {
  auto &s = state();
  {
    std::lock_guard lock(s.mutex);
    // The OS can repeat a level; handlers that already purged for it
    // have nothing new to decide until the level actually changes.
    if (!s.pending.empty() && s.pending.back() == level) return;
    s.pending.push_back(level);
    s.pending_count.store(s.pending.size(), std::memory_order_relaxed);
  }
  // An on-demand app may be asleep with a full cache. Without a frame
  // there'd be no tick to distribute through until the user clicked.
  frame_loop::request_frame();
}
} // namespace detail

// Handlers run on whichever thread ticks a SystemManager, in
// subscription order, never on a dispatch queue. Keep them to deciding
// and dropping: a handler may subscribe, unsubscribe, or simulate, and
// none of that disturbs the event being delivered (a simulated event
// waits for the next tick rather than recursing).
inline SubscriptionId subscribe(Handler handler) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  const SubscriptionId id = s.next_id++;
  s.handlers.emplace_back(id, std::move(handler));
  return id;
}

inline bool unsubscribe(SubscriptionId id) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return std::erase_if(s.handlers,
                       [id](const auto &entry) { return entry.first == id; }) > 0;
}

// Public on purpose. This is how an app tests its own handlers without
// pressuring a real machine, and how the library tests its caches in CI:
// the level takes exactly the path an OS event takes -- queued, a frame
// requested, distributed by the next tick -- rather than calling
// handlers behind the queue's back.
inline void simulate(Level level) { detail::enqueue(level); }

inline size_t pending() {
  return detail::state().pending_count.load(std::memory_order_relaxed);
}

// Deliver every pending event once. SystemManager::tick calls this
// before pre-update systems, so the first manager to tick after an event
// distributes it and the rest find an empty queue; calling it directly
// is fine for an app with its own loop. Returns events delivered.
inline size_t distribute() {
  auto &s = detail::state();
  if (s.pending_count.load(std::memory_order_relaxed) == 0) return 0;
  std::vector<Level> events;
  std::vector<std::pair<SubscriptionId, Handler>> handlers;
  {
    std::lock_guard lock(s.mutex);
    events.swap(s.pending);
    s.pending_count.store(0, std::memory_order_relaxed);
    handlers = s.handlers; // a handler may change the real list
  }
  for (const Level level : events)
    for (const auto &[_, handler] : handlers) handler(level);
  return events.size();
}

inline bool supported() {
#if defined(__APPLE__)
  return true;
#else
  // No source on this platform yet. simulate() and distribution still
  // work, so handlers stay testable; nothing will call them on its own.
  return false;
#endif
}

inline bool running() {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return s.source != nullptr;
}

#if defined(__APPLE__)
namespace detail {
// Heap context owned by the source. The event handler reads the source's
// data through it, and the cancellation handler -- which libdispatch
// runs on the same serial queue once the event handler can't run again --
// is what releases both objects and frees this. stop() therefore never
// touches a source a handler might still be looking at.
struct SourceContext {
  dispatch_queue_t queue = nullptr;
  dispatch_source_t source = nullptr;
};
inline void on_pressure(void *raw) {
  auto *context = static_cast<SourceContext *>(raw);
  const auto flags = dispatch_source_get_data(context->source);
  // A coalesced delivery can carry several bits. The most severe one is
  // the decision handlers have to make, so that's the one they hear.
  if (flags & DISPATCH_MEMORYPRESSURE_CRITICAL)
    enqueue(Level::Critical);
  else if (flags & DISPATCH_MEMORYPRESSURE_WARN)
    enqueue(Level::Warning);
  else if (flags & DISPATCH_MEMORYPRESSURE_NORMAL)
    enqueue(Level::Normal);
}
inline void on_cancelled(void *raw) {
  auto *context = static_cast<SourceContext *>(raw);
  dispatch_release(context->source);
  dispatch_release(context->queue);
  delete context;
}
} // namespace detail
#endif

// Start the platform source. Opt in, because an OS source in every test
// binary and headless tool would be a surprise; call it once at startup.
// True when a source is running afterwards, including when one already
// was, and false where the platform has none or creation failed.
inline bool start() {
#if defined(__APPLE__)
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  if (s.source) return true;
  auto *context = new detail::SourceContext{};
  context->queue =
      dispatch_queue_create("afterhours.memory-pressure", DISPATCH_QUEUE_SERIAL);
  if (context->queue)
    context->source = dispatch_source_create(
        DISPATCH_SOURCE_TYPE_MEMORYPRESSURE, 0,
        DISPATCH_MEMORYPRESSURE_NORMAL | DISPATCH_MEMORYPRESSURE_WARN |
            DISPATCH_MEMORYPRESSURE_CRITICAL,
        context->queue);
  if (!context->source) {
    if (context->queue) dispatch_release(context->queue);
    delete context;
    return false;
  }
  dispatch_set_context(context->source, context);
  dispatch_source_set_event_handler_f(context->source, &detail::on_pressure);
  dispatch_source_set_cancel_handler_f(context->source,
                                       &detail::on_cancelled);
  s.source = context;
  dispatch_resume(context->source);
  return true;
#else
  return false;
#endif
}

// Cancel the source. Events already queued still distribute on the next
// tick -- the pressure they're reporting didn't stop being true -- and
// start() can build a fresh source afterwards.
inline void stop() {
#if defined(__APPLE__)
  void *raw = nullptr;
  {
    auto &s = detail::state();
    std::lock_guard lock(s.mutex);
    raw = std::exchange(s.source, nullptr);
  }
  if (raw)
    dispatch_source_cancel(static_cast<detail::SourceContext *>(raw)->source);
#endif
}

} // namespace afterhours::memory_pressure

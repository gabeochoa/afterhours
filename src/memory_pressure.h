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

// Source enqueues; tick distributes before systems. macOS dispatch.
namespace afterhours::memory_pressure {

enum class Level { Normal, Warning, Critical };

using Handler = std::function<void(Level)>;
using SubscriptionId = uint64_t;

namespace detail {
struct State {
  std::mutex mutex;
  std::vector<std::pair<SubscriptionId, Handler>> handlers;
  std::vector<Level> pending;
  std::atomic<size_t> pending_count = 0;
  SubscriptionId next_id = 1;
  void *source = nullptr;
};
inline State &state() {
  static State s;
  return s;
}
inline void enqueue(Level level) {
  auto &s = state();
  {
    std::lock_guard lock(s.mutex);
    if (!s.pending.empty() && s.pending.back() == level) return;
    s.pending.push_back(level);
    s.pending_count.store(s.pending.size(), std::memory_order_relaxed);
  }
  frame_loop::request_frame();
}
}

// Handlers may subscribe/unsubscribe; simulated waits next tick.
inline SubscriptionId subscribe(Handler handler) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  const SubscriptionId id = s.next_id++;
  s.handlers.emplace_back(id, std::move(handler));
  return id;
}

// Unique lambda type makes static per call site.
template <class F> void subscribe_once(F handler) {
  static const bool done = (subscribe(std::move(handler)), true);
  (void)done;
}

// Caches: subscribe once, run clear at minimum or worse.
template <class F> void subscribe_once_from(Level minimum, F clear) {
  subscribe_once([minimum, clear = std::move(clear)](Level level) {
    if (level >= minimum) clear();
  });
}

inline bool unsubscribe(SubscriptionId id) {
  auto &s = detail::state();
  std::lock_guard lock(s.mutex);
  return std::erase_if(s.handlers,
                       [id](const auto &entry) { return entry.first == id; }) > 0;
}

inline void simulate(Level level) { detail::enqueue(level); }

inline size_t pending() {
  return detail::state().pending_count.load(std::memory_order_relaxed);
}

inline size_t distribute() {
  auto &s = detail::state();
  if (s.pending_count.load(std::memory_order_relaxed) == 0) return 0;
  std::vector<Level> events;
  std::vector<std::pair<SubscriptionId, Handler>> handlers;
  {
    std::lock_guard lock(s.mutex);
    events.swap(s.pending);
    s.pending_count.store(0, std::memory_order_relaxed);
    handlers = s.handlers;
  }
  for (const Level level : events)
    for (const auto &[_, handler] : handlers) handler(level);
  return events.size();
}

inline bool supported() {
#if defined(__APPLE__)
  return true;
#else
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
// Cancellation handler frees; stop() never touches source.
struct SourceContext {
  dispatch_queue_t queue = nullptr;
  dispatch_source_t source = nullptr;
};
inline void on_pressure(void *raw) {
  auto *context = static_cast<SourceContext *>(raw);
  const auto flags = dispatch_source_get_data(context->source);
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
}
#endif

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

}

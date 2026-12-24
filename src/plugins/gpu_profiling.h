#pragma once

// GPU time per render pass, so a CPU-bound frame and a GPU-bound one stop
// looking alike. GL_TIME_ELAPSED queries, harvested frames later: normal
// mode never waits, because a profiler that stalls the pipeline measures
// the stall. Sync mode is the deliberate exception, glFinish after every
// pass, for the afternoon when you need to know which pass the CPU is
// actually waiting on and do not care that the frame is ruined.
//
// Passes are sequential, not nested. GL has one active time-elapsed query,
// so a pass opened inside another is refused and counted rather than
// silently ending its parent. Beginning and ending a pass flushes
// raylib's draw batch, or the work would still be in a CPU buffer when the
// query closed; that flush is a real cost of turning this on.
//
// Real backend: raylib on macOS, where the GL 3.3+ headers and timer
// queries are there. Sokol/Metal, WebGL2 (its timer extension is a
// different API with disjoint results), none and Windows/Linux raylib
// report unavailable with a reason. Unavailable never reads as 0 ms.

#include "profiling.h"

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(AFTER_HOURS_USE_RAYLIB) && defined(__APPLE__) && \
    !defined(__EMSCRIPTEN__)
#define AFTERHOURS_GPU_PROFILING_GL 1
#include "../graphics.h"
#include <OpenGL/gl3.h>
#else
#define AFTERHOURS_GPU_PROFILING_GL 0
#endif

namespace afterhours::profiling::gpu {

enum struct Mode { Async, Sync };

struct PassSample {
  std::string name;
  double last_ms = 0;
  double total_ms = 0;
  std::uint64_t samples = 0;
  double average_ms() const {
    return samples ? total_ms / static_cast<double>(samples) : 0;
  }
};

// The query calls, behind an interface so the ring, the dropped frames and
// the sync arm can be tested without a GPU deciding when results are ready.
struct QueryBackend {
  virtual ~QueryBackend() = default;
  virtual bool supported(std::string &reason) = 0;
  virtual std::uint32_t create() = 0;
  virtual void destroy(std::uint32_t query) = 0;
  virtual void flush_batch() = 0;
  virtual void begin(std::uint32_t query) = 0;
  virtual void end() = 0;
  virtual bool ready(std::uint32_t query) = 0;
  virtual std::uint64_t result_ns(std::uint32_t query) = 0;
  virtual void finish() = 0;
};

#if AFTERHOURS_GPU_PROFILING_GL
struct GlQueryBackend : QueryBackend {
  bool supported(std::string &reason) override {
    // Startup shader and target work can leave a stray error queued;
    // draining it here keeps it from permanently disabling timing.
    while (glGetError() != GL_NO_ERROR) {
    }
    GLint bits = 0;
    glGetQueryiv(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &bits);
    if (bits == 0) {
      reason = "this GL context has no time-elapsed counter bits";
      return false;
    }
    if (const GLenum error = glGetError(); error != GL_NO_ERROR) {
      reason = "GL timer query probe failed with error " +
               std::to_string(error);
      return false;
    }
    return true;
  }
  std::uint32_t create() override {
    GLuint query = 0;
    glGenQueries(1, &query);
    return query;
  }
  void destroy(std::uint32_t query) override { glDeleteQueries(1, &query); }
  void flush_batch() override { raylib::rlDrawRenderBatchActive(); }
  void begin(std::uint32_t query) override {
    glBeginQuery(GL_TIME_ELAPSED, query);
  }
  void end() override { glEndQuery(GL_TIME_ELAPSED); }
  bool ready(std::uint32_t query) override {
    GLuint available = 0;
    glGetQueryObjectuiv(query, GL_QUERY_RESULT_AVAILABLE, &available);
    return available != 0;
  }
  std::uint64_t result_ns(std::uint32_t query) override {
    GLuint64 ns = 0;
    glGetQueryObjectui64v(query, GL_QUERY_RESULT, &ns);
    return ns;
  }
  void finish() override { glFinish(); }
};
#endif

inline std::unique_ptr<QueryBackend> default_backend(std::string &reason) {
#if AFTERHOURS_GPU_PROFILING_GL
  (void)reason;
  return std::make_unique<GlQueryBackend>();
#elif defined(__EMSCRIPTEN__)
  reason = "WebGL2 timer queries are a different API and not wired yet";
  return nullptr;
#elif defined(AFTER_HOURS_USE_RAYLIB)
  reason = "GL timer queries are wired for macOS raylib only so far";
  return nullptr;
#else
  reason = "no GL backend in this build";
  return nullptr;
#endif
}

struct ProfilerOptions {
  Mode mode = Mode::Async;
  // Passes waiting on the GPU before new ones are dropped. At four
  // passes a frame this is eight frames of slack; a GPU further behind
  // than that is the finding, and queueing queries forever hides it.
  std::size_t max_pending = 32;
};

class Profiler {
 public:
  using Options = ProfilerOptions;

  explicit Profiler(Options options = {}) : options_(options) {
    backend_ = default_backend(reason_);
  }
  Profiler(Options options, std::unique_ptr<QueryBackend> backend)
      : options_(options), backend_(std::move(backend)) {}
  Profiler(const Profiler &) = delete;
  Profiler &operator=(const Profiler &) = delete;
  ~Profiler() { shutdown(); }

  // Call with a live GL context. False, with reason(), where there is no
  // timer to be had.
  bool start() {
    if (running_) return true;
    if (!backend_) return false;
    if (!backend_->supported(reason_)) return false;
    running_ = true;
    return true;
  }
  bool available() const { return running_; }
  const std::string &reason() const { return reason_; }
  void set_mode(Mode mode) { options_.mode = mode; }
  Mode mode() const { return options_.mode; }
  std::uint64_t dropped() const { return dropped_; }
  std::uint64_t refused_nested() const { return refused_nested_; }
  std::size_t pending() const { return pending_.size(); }

  // Delete query objects. Call before the GL context dies; the destructor
  // is a backstop, not a plan.
  void shutdown() {
    if (backend_) {
      for (const auto &p : pending_) backend_->destroy(p.query);
      for (const auto q : free_) backend_->destroy(q);
      if (active_query_) backend_->destroy(active_query_);
    }
    pending_.clear();
    free_.clear();
    active_query_ = 0;
    active_name_.clear();
    running_ = false;
  }

  bool begin_pass(std::string_view name) {
    if (!running_) return false;
    if (active_query_) {
      ++refused_nested_;
      return false;
    }
    if (pending_.size() >= options_.max_pending) {
      ++dropped_;
      return false;
    }
    active_query_ = free_.empty() ? backend_->create() : free_.back();
    if (!free_.empty()) free_.pop_back();
    if (!active_query_) return false;
    active_name_ = name;
    backend_->flush_batch();
    backend_->begin(active_query_);
    return true;
  }

  void end_pass() {
    if (!active_query_) return;
    backend_->flush_batch();
    backend_->end();
    pending_.push_back({active_name_, active_query_});
    active_query_ = 0;
    active_name_.clear();
    if (options_.mode == Mode::Sync) {
      backend_->finish();
      poll();
    }
  }

  struct Pass {
    Profiler *profiler = nullptr;
    bool open = false;
    Pass() = default;
    Pass(Profiler &p, std::string_view name) : profiler(&p) {
      open = profiler->begin_pass(name);
    }
    Pass(const Pass &) = delete;
    Pass &operator=(const Pass &) = delete;
    Pass(Pass &&other) noexcept
        : profiler(other.profiler), open(other.open) {
      other.open = false;
    }
    ~Pass() {
      if (open) profiler->end_pass();
    }
  };
  Pass pass(std::string_view name) { return Pass(*this, name); }

  // Harvest what the GPU has finished, oldest first, stopping at the
  // first result that is not ready. Out-of-order harvesting would let an
  // old frame overwrite last_ms after a newer one landed.
  std::size_t poll() {
    std::size_t harvested = 0;
    while (!pending_.empty() && backend_->ready(pending_.front().query)) {
      const Pending p = pending_.front();
      pending_.pop_front();
      const double ms =
          static_cast<double>(backend_->result_ns(p.query)) / 1e6;
      PassSample &sample = samples_[p.name];
      sample.name = p.name;
      sample.last_ms = ms;
      sample.total_ms += ms;
      ++sample.samples;
      free_.push_back(p.query);
      ++harvested;
    }
    return harvested;
  }
  // Once a frame, after the last pass.
  void end_frame() {
    if (running_) poll();
  }

  std::vector<PassSample> samples() const {
    std::vector<PassSample> out;
    for (const auto &[name, sample] : samples_) out.push_back(sample);
    return out;
  }
  const PassSample *sample(std::string_view name) const {
    const auto it = samples_.find(std::string(name));
    return it == samples_.end() ? nullptr : &it->second;
  }

  // Into a CPU collector as counters, so dump_profile --json carries both
  // halves of the frame in one file.
  void publish(Collector &collector) const {
    for (const auto &[name, sample] : samples_)
      collector.counter("gpu." + name, "ms", sample.average_ms());
  }

 private:
  struct Pending {
    std::string name;
    std::uint32_t query;
  };
  Options options_;
  std::unique_ptr<QueryBackend> backend_;
  std::string reason_;
  bool running_ = false;
  std::deque<Pending> pending_;
  std::vector<std::uint32_t> free_;
  std::map<std::string, PassSample> samples_;
  std::uint32_t active_query_ = 0;
  std::string active_name_;
  std::uint64_t dropped_ = 0, refused_nested_ = 0;
};

} // namespace afterhours::profiling::gpu

#pragma once

// GPU time per render pass via GL_TIME_ELAPSED queries, harvested frames
// later so async mode never stalls. Passes are sequential (GL has one active
// query) and boundaries flush raylib's batch. macOS raylib only; elsewhere
// start() fails with reason(), never 0 ms.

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

// Interface so tests decide when results are ready, not a real GPU.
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
    // Drain stray startup errors, or they'd disable timing permanently.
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
  std::size_t max_pending = 32; // beyond this, passes drop and count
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

  // Needs a live GL context.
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

  // Call before the GL context dies.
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

  // Oldest first, stop at first unready: no old frame overwriting last_ms.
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

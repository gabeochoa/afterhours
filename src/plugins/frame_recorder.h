#pragma once

// Record the frame a game actually presented, at a fixed dt, without
// taking over its loop. RunConfig already has fixed_dt, but only
// graphics::run() reads it, and a game with its own loop is exactly the
// one that needs a recording to find a one-frame flash in a transition.
//
//   frame_recorder::FrameRecorder recorder;
//   if (auto cfg = frame_recorder::parse_record_args(argc, argv))
//     recorder.start(*cfg);
//   while (...) {
//     float dt = recorder.dt(graphics::get_delta_time());
//     ... update and draw with dt ...
//     recorder.capture();   // flushes the batch first
//   }
//   auto stats = recorder.finish();
//
// Capture readback still happens on the calling thread, because that's
// where the GPU context lives. Encoding doesn't: a writer thread owns a
// bounded queue, so a slow disk drops and counts frames instead of
// growing memory or stalling the game. With ffmpeg present the frames go
// down a raw RGBA pipe; without it they land as numbered PNGs.

#include <algorithm>
#include <charconv>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <format>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include "../capture_async.h"
#include "../graphics.h"
#include "../logging.h"
#include "../low_level_draw.h"

namespace afterhours::frame_recorder {

struct Config {
  std::filesystem::path path;
  int fps = 60;
  std::size_t queue_frames = 8;
  std::string ffmpeg = "ffmpeg";
  bool prefer_frames = false;
};

enum struct Sink { None, Ffmpeg, Frames, Callback };

struct Stats {
  Sink sink = Sink::None;
  std::filesystem::path output;
  std::uint64_t captured = 0;
  std::uint64_t written = 0;
  std::uint64_t dropped = 0;
  bool ok = true;
};

// --record clip.mp4 [--record-fps 30] [--record-frames] [--record-ffmpeg p]
// The = spellings work too. Nothing when --record isn't there, and a
// malformed fps keeps the default with an error rather than guessing.
inline std::optional<Config> parse_record_args(int argc,
                                               const char *const *argv) {
  Config cfg;
  bool found = false;
  const auto value = [&](int &i, std::string_view arg,
                         std::string_view flag) -> std::optional<std::string_view> {
    if (arg == flag)
      return i + 1 < argc ? std::optional<std::string_view>{argv[++i]}
                          : std::nullopt;
    if (arg.starts_with(flag) && arg.size() > flag.size() &&
        arg[flag.size()] == '=')
      return arg.substr(flag.size() + 1);
    return std::nullopt;
  };
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i] ? argv[i] : "";
    if (auto v = value(i, arg, "--record")) {
      cfg.path = std::string(*v);
      found = !v->empty();
    } else if (auto v = value(i, arg, "--record-fps")) {
      int fps = 0;
      const auto *first = v->data();
      const auto *last = first + v->size();
      if (std::from_chars(first, last, fps).ptr == last && fps > 0)
        cfg.fps = fps;
      else
        log_error("frame_recorder: --record-fps '{}' isn't a positive "
                  "number; keeping {}",
                  *v, cfg.fps);
    } else if (auto v = value(i, arg, "--record-ffmpeg")) {
      cfg.ffmpeg = std::string(*v);
    } else if (arg == "--record-frames") {
      cfg.prefer_frames = true;
    }
  }
  return found ? std::optional<Config>{cfg} : std::nullopt;
}

class FrameRecorder {
public:
  using FrameSink =
      std::function<bool(const RGBACapture &, std::uint64_t index)>;

  FrameRecorder() = default;
  FrameRecorder(const FrameRecorder &) = delete;
  FrameRecorder &operator=(const FrameRecorder &) = delete;
  ~FrameRecorder() { finish(); }

  bool start(Config cfg) { return start_with_sink(std::move(cfg), {}); }

  // A caller-owned sink, for tests and for games that want the frames
  // themselves. It runs on the writer thread.
  bool start_with_sink(Config cfg, FrameSink sink) {
    if (active_) {
      log_error("frame_recorder: already recording to '{}'",
                cfg_.path.string());
      return false;
    }
    if (cfg.path.empty() && !sink) {
      log_error("frame_recorder: no output path");
      return false;
    }
    cfg_ = std::move(cfg);
    if (cfg_.fps <= 0)
      cfg_.fps = 60;
    cfg_.queue_frames = std::max<std::size_t>(1, cfg_.queue_frames);
    sink_ = std::move(sink);
    stats_ = {};
    stats_.sink = sink_ ? Sink::Callback : Sink::None;
    stats_.output = cfg_.path;
    width_ = height_ = 0;
    stopping_ = false;
    active_ = true;
    writer_ = std::thread([this] { write_loop(); });
    return true;
  }

  [[nodiscard]] bool active() const { return active_; }

  // The fixed step while recording, the game's own dt otherwise. This is
  // the whole integration a hand-written loop needs.
  [[nodiscard]] float dt(float wall_dt) const {
    return active_ ? 1.f / static_cast<float>(cfg_.fps) : wall_dt;
  }

  // The frame in the graphics render texture. The batch flush comes first:
  // without it the last batch is simply missing, which is the bug that
  // made the game's hand-rolled recorder lie about transitions.
  bool capture() {
    if (!active_)
      return false;
    flush_draw_batch();
    auto frame = capture_render_texture_rgba(graphics::get_render_texture());
    if (!frame) {
      log_error("frame_recorder: the backend couldn't read the frame back");
      return false;
    }
    return capture(std::move(*frame));
  }

  // A frame from the game's own target, already read back.
  bool capture(RGBACapture frame) {
    if (!active_ || frame.width <= 0 || frame.height <= 0)
      return false;
    std::lock_guard lock(mutex_);
    const std::uint64_t index = stats_.captured++;
    if (width_ == 0) {
      width_ = frame.width;
      height_ = frame.height;
    } else if (frame.width != width_ || frame.height != height_) {
      stats_.dropped++;
      log_error("frame_recorder: frame {} is {}x{}, the recording is "
                "{}x{}; dropped",
                index, frame.width, frame.height, width_, height_);
      return false;
    }
    if (queue_.size() >= cfg_.queue_frames) {
      stats_.dropped++;
      return false;
    }
    queue_.push_back({index, std::move(frame)});
    ready_.notify_one();
    return true;
  }

  [[nodiscard]] Stats stats() {
    std::lock_guard lock(mutex_);
    return stats_;
  }

  // Stop accepting, drain what queued, close the pipe and wait for ffmpeg.
  Stats finish() {
    if (!active_)
      return stats_;
    active_ = false;
    {
      std::lock_guard lock(mutex_);
      stopping_ = true;
    }
    ready_.notify_all();
    if (writer_.joinable())
      writer_.join();
    return stats_;
  }

private:
  std::filesystem::path frames_dir() const {
    if (cfg_.path.has_extension())
      return cfg_.path.parent_path() /
             std::format("{}-frames", cfg_.path.stem().string());
    return cfg_.path;
  }

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
  // No shell: the output path and the ffmpeg name can't turn into shell
  // syntax, and an error pipe tells a missing ffmpeg apart from a running
  // one, which is what makes the PNG fallback trustworthy.
  bool spawn_ffmpeg() {
    int in_pipe[2];
    int err_pipe[2];
    if (::pipe(in_pipe) != 0 || ::pipe(err_pipe) != 0)
      return false;
    ::fcntl(err_pipe[1], F_SETFD, FD_CLOEXEC);
    const pid_t pid = ::fork();
    if (pid < 0)
      return false;
    if (pid == 0) {
      ::dup2(in_pipe[0], STDIN_FILENO);
      ::close(in_pipe[0]);
      ::close(in_pipe[1]);
      ::close(err_pipe[0]);
      std::vector<std::string> args{
          cfg_.ffmpeg, "-loglevel", "error", "-y",
          "-f", "rawvideo", "-pix_fmt", "rgba",
          "-s", std::format("{}x{}", width_, height_),
          "-r", std::format("{}", cfg_.fps), "-i", "-", "-an",
          "-vf", "pad=iw+mod(iw\\,2):ih+mod(ih\\,2)",
          "-pix_fmt", "yuv420p", cfg_.path.string()};
      std::vector<char *> argv;
      for (auto &a : args)
        argv.push_back(a.data());
      argv.push_back(nullptr);
      ::execvp(argv.front(), argv.data());
      const int e = errno;
      (void)::write(err_pipe[1], &e, sizeof(e));
      ::_exit(127);
    }
    ::close(in_pipe[0]);
    ::close(err_pipe[1]);
    int e = 0;
    const bool failed = ::read(err_pipe[0], &e, sizeof(e)) > 0;
    ::close(err_pipe[0]);
    if (failed) {
      ::close(in_pipe[1]);
      ::waitpid(pid, nullptr, 0);
      return false;
    }
    std::signal(SIGPIPE, SIG_IGN);
    pipe_ = in_pipe[1];
    child_ = pid;
    return true;
  }

  bool write_pipe(const RGBACapture &frame) {
    const char *data = reinterpret_cast<const char *>(frame.pixels.data());
    std::size_t left = frame.pixels.size();
    while (left > 0) {
      const ssize_t n = ::write(pipe_, data, left);
      if (n <= 0)
        return false;
      data += n;
      left -= static_cast<std::size_t>(n);
    }
    return true;
  }

  bool close_pipe() {
    if (pipe_ < 0)
      return true;
    ::close(pipe_);
    pipe_ = -1;
    int status = 0;
    return ::waitpid(child_, &status, 0) >= 0 && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0;
  }
#endif

  void choose_sink() {
    if (sink_)
      return;
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (!cfg_.prefer_frames && cfg_.path.has_extension() && spawn_ffmpeg()) {
      stats_.sink = Sink::Ffmpeg;
      return;
    }
    if (!cfg_.prefer_frames && cfg_.path.has_extension())
      log_warn("frame_recorder: '{}' didn't run; writing PNG frames "
               "instead",
               cfg_.ffmpeg);
#else
    if (!cfg_.prefer_frames)
      log_error("@notimplemented frame_recorder's ffmpeg pipe on this "
                "platform; writing PNG frames");
#endif
    stats_.sink = Sink::Frames;
    stats_.output = frames_dir();
    std::error_code ec;
    std::filesystem::create_directories(stats_.output, ec);
    if (ec)
      stats_.ok = false;
  }

  bool write_one(const RGBACapture &frame, std::uint64_t index) {
    try {
      if (sink_)
        return sink_(frame, index);
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
      if (stats_.sink == Sink::Ffmpeg)
        return write_pipe(frame);
#endif
      return capture_async::save_png(
          frame, stats_.output / std::format("frame_{:06}.png", index));
    } catch (...) {
      return false;
    }
  }

  void write_loop() {
    for (;;) {
      std::pair<std::uint64_t, RGBACapture> item;
      {
        std::unique_lock lock(mutex_);
        ready_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
        if (queue_.empty())
          break;
        item = std::move(queue_.front());
        queue_.pop_front();
        if (stats_.sink == Sink::None)
          choose_sink();
      }
      const bool ok = write_one(item.second, item.first);
      std::lock_guard lock(mutex_);
      if (ok)
        stats_.written++;
      else
        stats_.ok = false;
    }
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
    if (stats_.sink == Sink::Ffmpeg && !close_pipe()) {
      log_error("frame_recorder: ffmpeg didn't exit cleanly for '{}'",
                cfg_.path.string());
      stats_.ok = false;
    }
#endif
  }

  Config cfg_;
  FrameSink sink_;
  Stats stats_;
  bool active_ = false;
  bool stopping_ = false;
  int width_ = 0;
  int height_ = 0;
  std::deque<std::pair<std::uint64_t, RGBACapture>> queue_;
  std::mutex mutex_;
  std::condition_variable ready_;
  std::thread writer_;
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
  int pipe_ = -1;
  pid_t child_ = -1;
#endif
};

} // namespace afterhours::frame_recorder

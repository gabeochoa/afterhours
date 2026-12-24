#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "logging.h"
#include "render_capture.h"

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#define AFTERHOURS_VIDEO_POSIX 1
#include <cerrno>
#include <csignal>
#include <cstring>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <crt_externs.h>
#endif
#endif

namespace afterhours::video {

// Recording a playthrough without a thousand PNGs.
//
// Toss's 31-second capture at 30fps was 932 readbacks, each one a full
// PNG encode of a noisy CRT image, and the frames weren't zero-padded so
// its script sorted them numerically before ffmpeg would take them. The
// readback itself is unavoidable, but nothing after it needs to touch a
// PNG: this pipes the RGBA frames straight into an encoder as they're
// rendered, from a writer thread the game never waits on.
//
// The queue is bounded on purpose, and by default a full one makes the
// game wait. That sounded wrong until the first headless test submitted
// twelve frames faster than `cat` could drain them and lost three: a
// deterministic recording would rather run at the encoder's pace than
// come back with holes in it. A live capture that can't stall sets
// drop_when_full, and then a full queue drops the new frame and counts
// it. Either way the stats account for every submitted frame, and
// finish() drains what's queued, closes the pipe and waits for the
// encoder, so shutdown doesn't truncate the tail.
//
// ffmpeg has to be installed. When it isn't, the first record() fails
// with the path it looked for and no file is left behind, rather than a
// recording that quietly becomes nothing. Windows and Emscripten refuse
// the same way: there's no subprocess here for either yet, and pretending
// would be worse than saying so.

struct RecordConfig {
  std::string path;            // H.264 in whatever container this names
  int fps = 30;                // what the encoder is told the frames are
  std::string encoder = "ffmpeg";
  std::size_t queue_frames = 8;
  bool drop_when_full = false;
};

struct RecordStats {
  std::uint64_t accepted = 0;
  std::uint64_t written = 0;
  std::uint64_t dropped = 0;   // the queue was full
  std::uint64_t rejected = 0;  // bad size, bad pixels, or already finished
  std::uint64_t bytes_written = 0;
  int width = 0;
  int height = 0;
  int fps = 0;
};

class VideoRecorder {
public:
  explicit VideoRecorder(RecordConfig config) : config_(std::move(config)) {
    stats_.fps = config_.fps;
  }
  ~VideoRecorder() {
    if (started_ && !finished_)
      finish();
  }
  VideoRecorder(const VideoRecorder &) = delete;
  VideoRecorder &operator=(const VideoRecorder &) = delete;

  // Queue one rendered frame. The first frame starts the encoder, since
  // that's when the size is known, and every later frame has to match
  // it: a resize mid-recording is a new recording, not a frame the
  // encoder can be lied to about.
  bool record(RGBACapture frame) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (finished_ || closing_) {
      stats_.rejected++;
      return false;
    }
    const auto expected = static_cast<std::size_t>(frame.width) *
                          static_cast<std::size_t>(frame.height) * 4;
    if (frame.width <= 0 || frame.height <= 0 ||
        frame.pixels.size() != expected) {
      stats_.rejected++;
      if (error_.empty())
        error_ = "video: a frame arrived with bad dimensions or pixels";
      return false;
    }
    if (!started_ && !start(frame.width, frame.height))
      return false;
    if (frame.width != stats_.width || frame.height != stats_.height) {
      stats_.rejected++;
      if (error_.empty())
        error_ = "video: frame size changed from " +
                 std::to_string(stats_.width) + "x" +
                 std::to_string(stats_.height) + " to " +
                 std::to_string(frame.width) + "x" +
                 std::to_string(frame.height);
      return false;
    }
    if (!config_.drop_when_full)
      space_.wait(lock, [&] {
        return closing_ || finished_ || !error_.empty() ||
               queue_.size() < config_.queue_frames;
      });
    if (finished_ || closing_ || !error_.empty()) {
      stats_.rejected++;
      return false;
    }
    if (queue_.size() >= config_.queue_frames) {
      stats_.dropped++;
      return false;
    }
    queue_.push(std::move(frame));
    stats_.accepted++;
    ready_.notify_one();
    return true;
  }

  // Drain the queue, close the pipe, wait for the encoder. Safe to call
  // twice; the second call answers what the first one did.
  bool finish() {
#ifdef AFTERHOURS_VIDEO_POSIX
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (finished_)
        return result_;
      finished_ = true;
      if (!started_) {
        if (error_.empty())
          error_ = "video: nothing was recorded";
        result_ = false;
        return result_;
      }
      closing_ = true;
    }
    ready_.notify_all();
    space_.notify_all();
    if (writer_.joinable())
      writer_.join();
    if (write_fd_ >= 0) {
      close(write_fd_);
      write_fd_ = -1;
    }
    int status = 0;
    while (waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (WIFEXITED(status) && WEXITSTATUS(status) != 0 && error_.empty())
      error_ = "video: " + config_.encoder + " exited with status " +
               std::to_string(WEXITSTATUS(status));
    else if (WIFSIGNALED(status) && error_.empty())
      error_ = "video: " + config_.encoder + " died on signal " +
               std::to_string(WTERMSIG(status));
    result_ = error_.empty() && stats_.written == stats_.accepted;
    if (!result_ && error_.empty())
      error_ = "video: the encoder didn't take every queued frame";
    return result_;
#else
    std::lock_guard<std::mutex> lock(mutex_);
    finished_ = true;
    result_ = false;
    return result_;
#endif
  }

  RecordStats stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
  }
  std::string error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return error_;
  }
  const RecordConfig &config() const { return config_; }

private:
  // Called with mutex_ held, on the first frame.
  bool start(int width, int height) {
    if (config_.path.empty() || config_.fps <= 0 || config_.fps > 240 ||
        config_.queue_frames == 0 || config_.encoder.empty()) {
      error_ = "video: recording needs a path, an encoder, 1 to 240 fps "
               "and a queue of at least one frame";
      return false;
    }
#ifndef AFTERHOURS_VIDEO_POSIX
    (void)width;
    (void)height;
    error_ = "video: recording through an encoder isn't supported on "
             "this platform yet";
    return false;
#else
    stats_.width = width;
    stats_.height = height;
    // A dead encoder has to become an error we can report, not a signal
    // that takes the game down with it.
    std::signal(SIGPIPE, SIG_IGN);

    int fds[2];
    if (pipe(fds) != 0) {
      error_ = std::string("video: pipe failed: ") + std::strerror(errno);
      return false;
    }
    // yuv420p wants even sides; padding one black row or column keeps
    // an odd-sized window recordable instead of failing in the encoder.
    std::vector<std::string> args = {
        config_.encoder,
        "-hide_banner",
        "-loglevel",
        "error",
        "-y",
        "-f",
        "rawvideo",
        "-pix_fmt",
        "rgba",
        "-s",
        std::to_string(width) + "x" + std::to_string(height),
        "-r",
        std::to_string(config_.fps),
        "-i",
        "-",
        "-an",
        "-vf",
        "pad=ceil(iw/2)*2:ceil(ih/2)*2",
        "-c:v",
        "libx264",
        "-pix_fmt",
        "yuv420p",
        config_.path};
    std::vector<char *> argv;
    for (auto &a : args)
      argv.push_back(a.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, fds[0], STDIN_FILENO);
    posix_spawn_file_actions_addclose(&actions, fds[0]);
    posix_spawn_file_actions_addclose(&actions, fds[1]);
#ifdef __APPLE__
    char **env = *_NSGetEnviron();
#else
    extern char **environ;
    char **env = environ;
#endif
    const int spawned = posix_spawnp(&pid_, config_.encoder.c_str(), &actions,
                                     nullptr, argv.data(), env);
    posix_spawn_file_actions_destroy(&actions);
    close(fds[0]);
    if (spawned != 0) {
      close(fds[1]);
      error_ = "video: couldn't start encoder '" + config_.encoder +
               "': " + std::strerror(spawned) +
               ". Install ffmpeg, or point --record-encoder at one.";
      return false;
    }
    write_fd_ = fds[1];
    started_ = true;
    writer_ = std::thread([this] { write_loop(); });
    return true;
#endif
  }

#ifdef AFTERHOURS_VIDEO_POSIX
  void write_loop() {
    while (true) {
      RGBACapture frame;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        ready_.wait(lock, [&] { return closing_ || !queue_.empty(); });
        if (queue_.empty())
          return; // closing, and the tail has been written
        frame = std::move(queue_.front());
        queue_.pop();
        space_.notify_one();
      }
      std::size_t sent = 0;
      while (sent < frame.pixels.size()) {
        const ssize_t n =
            write(write_fd_, frame.pixels.data() + sent,
                  frame.pixels.size() - sent);
        if (n < 0 && errno == EINTR)
          continue;
        if (n <= 0) {
          std::lock_guard<std::mutex> lock(mutex_);
          if (error_.empty())
            error_ = std::string("video: the encoder stopped reading: ") +
                     std::strerror(errno);
          space_.notify_all(); // nobody will drain the queue now
          return;
        }
        sent += static_cast<std::size_t>(n);
      }
      std::lock_guard<std::mutex> lock(mutex_);
      stats_.written++;
      stats_.bytes_written += sent;
    }
  }
#endif

  RecordConfig config_;
  mutable std::mutex mutex_;
  std::condition_variable ready_;
  std::condition_variable space_;
  std::queue<RGBACapture> queue_;
  RecordStats stats_;
  std::string error_;
  bool started_ = false;
  bool closing_ = false;
  bool finished_ = false;
  bool result_ = false;
#ifdef AFTERHOURS_VIDEO_POSIX
  std::thread writer_;
  pid_t pid_ = -1;
  int write_fd_ = -1;
#endif
};

} // namespace afterhours::video

#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "../frame_loop.h"
#include "../logging.h"

namespace afterhours::jobs {

enum class Priority { Foreground, Background };

using JobId = uint32_t;

template <typename T> class Task {
  std::future<T> future;
  std::stop_source stop{std::nostopstate};
  bool was_rejected = false;

public:
  Task() = default;
  Task(std::future<T> f, std::stop_source s, bool rejected = false)
      : future(std::move(f)), stop(std::move(s)), was_rejected(rejected) {}
  Task(Task &&other) noexcept
      : future(std::move(other.future)), stop(std::move(other.stop)),
        was_rejected(other.was_rejected) {
    other.was_rejected = false;
  }
  Task &operator=(Task &&other) noexcept {
    if (this != &other) {
      cancel();
      future = std::move(other.future);
      stop = std::move(other.stop);
      was_rejected = other.was_rejected;
      other.was_rejected = false;
    }
    return *this;
  }
  Task(const Task &) = delete;
  Task &operator=(const Task &) = delete;
  ~Task() { cancel(); }

  [[nodiscard]] bool valid() const { return future.valid(); }
  [[nodiscard]] bool rejected() const { return was_rejected; }
  [[nodiscard]] bool can_cancel() const {
    return valid() && stop.stop_possible();
  }
  [[nodiscard]] bool cancellation_requested() const {
    return stop.stop_requested();
  }
  [[nodiscard]] bool ready() const {
    return valid() && future.wait_for(std::chrono::seconds(0)) ==
                          std::future_status::ready;
  }
  void cancel() { stop.request_stop(); }
  T get() { return future.get(); }
  std::optional<T> poll() {
    if (!ready())
      return std::nullopt;
    return future.get();
  }
  template <typename Rep, typename Period>
  std::future_status wait_for(std::chrono::duration<Rep, Period> d) const {
    return future.wait_for(d);
  }
};

template <typename T> Task<T> completed(T value) {
  std::promise<T> done;
  done.set_value(std::move(value));
  return Task<T>(done.get_future(), std::stop_source{std::nostopstate});
}

class Pool {
  struct Job {
    using RunFn = std::function<std::function<void()>(std::stop_token)>;

    JobId id = 0;
    std::stop_source stop;
    RunFn run;
    std::function<void()> dropped;
    bool cancellable = true;
    bool drains_on_shutdown = false;
  };
  struct Running {
    JobId id;
    std::stop_source stop;
    bool cancellable = true;
  };
  struct Done {
    using Fn = std::function<void()>;

    JobId id;
    Fn deliver;
  };

  std::mutex mutex;
  std::condition_variable ready;
  std::deque<Job> foreground;
  std::deque<Job> background;
  std::deque<Done> mailbox;
  std::vector<std::optional<Running>> running;
  std::vector<std::thread> workers;
  std::thread::id owner = std::this_thread::get_id();
  size_t capacity;
  size_t background_limit;
  size_t background_active = 0;
  JobId next_id = 1;
  bool stopping = false;

  void work(size_t slot) {
    std::unique_lock lock(mutex);
    for (;;) {
      ready.wait(lock, [&] {
        return (stopping && foreground.empty() && background.empty()) ||
               !foreground.empty() ||
               (!background.empty() && background_active < background_limit);
      });
      if (foreground.empty() && background.empty()) return;
      const bool is_background = foreground.empty();
      auto &queue = is_background ? background : foreground;
      Job job = std::move(queue.front());
      queue.pop_front();
      if (is_background) background_active++;
      running[slot] = Running{job.id, job.stop, job.cancellable};
      lock.unlock();
      Done::Fn deliver = job.run(job.stop.get_token());
      lock.lock();
      running[slot].reset();
      if (is_background) background_active--;
      if (deliver && !stopping && !job.stop.stop_requested()) {
        mailbox.push_back({job.id, std::move(deliver)});
        frame_loop::request_frame();
      } else if (!deliver && !stopping) {
        frame_loop::request_frame();
      }
      ready.notify_all();
    }
  }

  void require_owner(const char *what) const {
    if (std::this_thread::get_id() == owner) return;
    log_error("jobs::Pool::{} called off the thread that created the pool",
              what);
    std::abort();
  }

public:
  Pool(size_t threads, size_t queue_capacity)
      : running(threads), capacity(queue_capacity),
        background_limit(threads > 1 ? threads - 1 : 1) {
    if (threads == 0 || queue_capacity == 0) {
      log_error("jobs::Pool needs at least one thread and one queue slot, "
                "got {} threads and {} slots",
                threads, queue_capacity);
      std::abort();
    }
    for (size_t slot = 0; slot < threads; slot++)
      workers.emplace_back([this, slot] { work(slot); });
  }
  Pool(const Pool &) = delete;
  Pool &operator=(const Pool &) = delete;
  ~Pool() { shutdown(); }

  template <class Work, class Deliver>
  std::optional<JobId> submit(Work work, Deliver deliver,
                              Priority priority = Priority::Foreground) {
    using T = std::invoke_result_t<Work &, std::stop_token>;
    static_assert(!std::is_void_v<T>, "a job must return its result");
    Job::RunFn run = [work = std::move(work), deliver = std::move(deliver)](
                         std::stop_token stop) mutable -> Done::Fn {
      auto value = std::make_shared<T>(work(stop));
      return [value, deliver = std::move(deliver)]() mutable {
        deliver(std::move(*value));
      };
    };
    Job job;
    job.run = std::move(run);
    return enqueue(std::move(job), priority);
  }

  template <class Work>
  auto launch(Work work, Priority priority = Priority::Foreground,
              std::invoke_result_t<Work &, std::stop_token> rejected = {},
              bool cancellable = true) {
    using T = std::invoke_result_t<Work &, std::stop_token>;
    static_assert(!std::is_void_v<T>, "a job must return its result");
    std::stop_source stop;
    auto promise = std::make_shared<std::promise<T>>();
    auto future = promise->get_future();
    Job job;
    job.stop = stop;
    job.cancellable = cancellable;
    job.drains_on_shutdown = true;
    job.run = [work = std::move(work), promise](std::stop_token token) mutable
        -> Done::Fn {
      try {
        promise->set_value(token.stop_requested() ? T{} : work(token));
      } catch (...) {
        promise->set_exception(std::current_exception());
      }
      return {};
    };
    job.dropped = [promise] {
      try {
        promise->set_value(T{});
      } catch (...) {
        promise->set_exception(std::current_exception());
      }
    };
    const bool accepted = enqueue(std::move(job), priority).has_value();
    if (!accepted)
      promise->set_value(std::move(rejected));
    return Task<T>(std::move(future),
                   cancellable ? std::move(stop)
                               : std::stop_source{std::nostopstate},
                   !accepted);
  }

private:
  std::optional<JobId> enqueue(Job job, Priority priority) {
    std::lock_guard lock(mutex);
    const size_t queued = foreground.size() + background.size();
    const size_t limit = priority == Priority::Background
                             ? capacity - capacity / 4
                             : capacity;
    if (stopping || queued >= limit) return std::nullopt;
    job.id = next_id++;
    const JobId id = job.id;
    auto &queue = priority == Priority::Background ? background : foreground;
    queue.push_back(std::move(job));
    ready.notify_all();
    return id;
  }

public:

  void cancel(JobId id) {
    std::function<void()> dropped;
    {
      std::lock_guard lock(mutex);
      for (auto *queue : {&foreground, &background})
        std::erase_if(*queue, [&](const Job &job) {
          if (job.id != id || !job.cancellable)
            return false;
          dropped = job.dropped;
          return true;
        });
      for (auto &slot : running)
        if (slot && slot->id == id && slot->cancellable)
          slot->stop.request_stop();
      std::erase_if(mailbox, [id](const Done &done) { return done.id == id; });
    }
    if (dropped)
      dropped();
  }

  size_t drain() {
    require_owner("drain");
    size_t pending;
    {
      std::lock_guard lock(mutex);
      pending = mailbox.size();
    }
    size_t delivered = 0;
    for (; delivered < pending; delivered++) {
      Done::Fn deliver;
      {
        std::lock_guard lock(mutex);
        if (mailbox.empty()) break;
        deliver = std::move(mailbox.front().deliver);
        mailbox.pop_front();
      }
      deliver();
    }
    return delivered;
  }

  void shutdown() {
    require_owner("shutdown");
    {
      std::lock_guard lock(mutex);
      stopping = true;
      for (auto *queue : {&foreground, &background})
        std::erase_if(*queue,
                      [](const Job &job) { return !job.drains_on_shutdown; });
      mailbox.clear();
      for (auto &slot : running)
        if (slot && slot->cancellable) slot->stop.request_stop();
    }
    ready.notify_all();
    for (auto &worker : workers)
      if (worker.joinable()) worker.join();
  }
};

} // namespace afterhours::jobs

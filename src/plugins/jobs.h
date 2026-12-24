#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "../frame_loop.h"
#include "../logging.h"

namespace afterhours::jobs {

enum class Priority { Foreground, Background };

using JobId = uint32_t;

class Pool {
  struct Job {
    using RunFn = std::function<std::function<void()>(std::stop_token)>;

    JobId id;
    std::stop_source stop;
    RunFn run;
  };
  struct Running {
    JobId id;
    std::stop_source stop;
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
  std::map<std::string, JobId> keyed;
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
        return stopping || !foreground.empty() ||
               (!background.empty() && background_active < background_limit);
      });
      if (stopping) return;
      const bool is_background = foreground.empty();
      auto &queue = is_background ? background : foreground;
      Job job = std::move(queue.front());
      queue.pop_front();
      if (is_background) background_active++;
      running[slot] = Running{job.id, job.stop};
      lock.unlock();
      Done::Fn deliver = job.run(job.stop.get_token());
      lock.lock();
      running[slot].reset();
      if (is_background) background_active--;
      if (!stopping && !job.stop.stop_requested()) {
        mailbox.push_back({job.id, std::move(deliver)});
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

private:
  // Under the mutex. A running job's stop token also keeps its result out
  // of the mailbox, so no fence is needed when results are offered.
  void drop(JobId id) {
    for (auto *queue : {&foreground, &background})
      std::erase_if(*queue, [id](const Job &job) { return job.id == id; });
    for (auto &slot : running)
      if (slot && slot->id == id) slot->stop.request_stop();
    std::erase_if(mailbox, [id](const Done &done) { return done.id == id; });
  }

  template <class Work, class Deliver>
  std::optional<JobId> submit_impl(std::string_view key, Work work,
                                   Deliver deliver, Priority priority,
                                   bool replacing = false) {
    using T = std::invoke_result_t<Work &, std::stop_token>;
    static_assert(!std::is_void_v<T>, "a job must return its result");
    Job::RunFn run = [work = std::move(work), deliver = std::move(deliver)](
                         std::stop_token stop) mutable -> Done::Fn {
      auto value = std::make_shared<T>(work(stop));
      return [value, deliver = std::move(deliver)]() mutable {
        deliver(std::move(*value));
      };
    };
    std::lock_guard lock(mutex);
    std::optional<JobId> superseded;
    if (!key.empty())
      if (const auto found = keyed.find(std::string(key));
          found != keyed.end()) {
        if (!replacing) return found->second;
        superseded = found->second;
      }
    const size_t queued = foreground.size() + background.size();
    const size_t limit = priority == Priority::Background
                             ? capacity - capacity / 4
                             : capacity;
    // Decide refusal before touching the old job, so it claims nothing; a
    // superseded queued job hands its slot to the replacement.
    const bool queued_old =
        superseded && [&] {
          for (auto *q : {&foreground, &background})
            for (const auto &job : *q)
              if (job.id == *superseded) return true;
          return false;
        }();
    if (stopping || queued - (queued_old ? 1 : 0) >= limit)
      return std::nullopt;
    if (superseded) drop(*superseded);
    const JobId id = next_id++;
    auto &queue = priority == Priority::Background ? background : foreground;
    queue.push_back({id, std::stop_source{}, std::move(run)});
    if (!key.empty()) keyed[std::string(key)] = id;
    ready.notify_all();
    return id;
  }

public:
  template <class Work, class Deliver>
  std::optional<JobId> submit(Work work, Deliver deliver,
                              Priority priority = Priority::Foreground) {
    return submit_impl({}, std::move(work), std::move(deliver), priority);
  }

  // One live job per key. A duplicate while the first is queued, running,
  // or waiting in the mailbox returns the first job's id and drops its own
  // work and delivery, so per-frame "make sure this is loading" calls are
  // cheap. The key frees just before delivery runs, which lets a delivery
  // resubmit its own key; cancel frees it too. A capacity refusal claims
  // nothing.
  template <class Work, class Deliver>
  std::optional<JobId> submit_keyed(std::string_view key, Work work,
                                    Deliver deliver,
                                    Priority priority = Priority::Foreground) {
    if (key.empty()) {
      log_error("jobs::Pool::submit_keyed needs a nonempty key");
      return std::nullopt;
    }
    return submit_impl(key, std::move(work), std::move(deliver), priority);
  }

  // Latest wins for a key: the superseded job is dequeued, stopped, or its
  // undrained result dropped, so A -> B -> A delivers only the last A.
  // Shares submit_keyed's key table; a capacity refusal claims nothing.
  template <class Work, class Deliver>
  std::optional<JobId> submit_replacing(std::string_view key, Work work,
                                        Deliver deliver,
                                        Priority priority =
                                            Priority::Foreground) {
    if (key.empty()) {
      log_error("jobs::Pool::submit_replacing needs a nonempty key");
      return std::nullopt;
    }
    return submit_impl(key, std::move(work), std::move(deliver), priority,
                       true);
  }

  bool has_key(std::string_view key) {
    std::lock_guard lock(mutex);
    return keyed.contains(std::string(key));
  }

  void cancel(JobId id) {
    std::lock_guard lock(mutex);
    drop(id);
    std::erase_if(keyed, [id](const auto &entry) { return entry.second == id; });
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
        const JobId id = mailbox.front().id;
        deliver = std::move(mailbox.front().deliver);
        mailbox.pop_front();
        std::erase_if(keyed,
                      [id](const auto &entry) { return entry.second == id; });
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
      foreground.clear();
      background.clear();
      mailbox.clear();
      keyed.clear();
      for (auto &slot : running)
        if (slot) slot->stop.request_stop();
    }
    ready.notify_all();
    for (auto &worker : workers)
      if (worker.joinable()) worker.join();
  }
};

} // namespace afterhours::jobs

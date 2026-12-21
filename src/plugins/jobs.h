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
    std::string key;
    uint64_t generation = 0;
  };
  struct Running {
    JobId id;
    std::stop_source stop;
  };
  struct Done {
    using Fn = std::function<void()>;

    JobId id;
    Fn deliver;
    std::string key;
    uint64_t generation = 0;
  };
  struct KeyState {
    JobId id;
    uint64_t generation;
  };

  std::mutex mutex;
  std::condition_variable ready;
  std::deque<Job> foreground;
  std::deque<Job> background;
  std::deque<Done> mailbox;
  std::vector<std::optional<Running>> running;
  std::vector<std::thread> workers;
  std::map<std::string, KeyState> keyed;
  std::thread::id owner = std::this_thread::get_id();
  size_t capacity;
  size_t background_limit;
  size_t background_active = 0;
  JobId next_id = 1;
  uint64_t next_generation = 1;
  bool stopping = false;

  // The generation fence, checked under the mutex both when a worker
  // offers a result and again when drain() takes one out. An unkeyed job
  // (generation 0) always passes; a keyed one passes only while the shared
  // key table still points at its exact id and generation, so A -> B -> A
  // cannot deliver the old A even though the key matches again.
  bool current(const std::string &key, uint64_t generation, JobId id) const {
    if (key.empty()) return true;
    const auto found = keyed.find(key);
    return found != keyed.end() && found->second.id == id &&
           found->second.generation == generation;
  }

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
      if (!stopping && !job.stop.stop_requested() &&
          current(job.key, job.generation, job.id)) {
        mailbox.push_back(
            {job.id, std::move(deliver), job.key, job.generation});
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
    if (!key.empty()) {
      if (const auto found = keyed.find(std::string(key));
          found != keyed.end()) {
        if (!replacing) return found->second.id;
        superseded = found->second.id;
      }
    }
    const size_t queued = foreground.size() + background.size();
    const size_t limit = priority == Priority::Background
                             ? capacity - capacity / 4
                             : capacity;
    // A superseded queued job hands its slot to the replacement, so it does
    // not count against capacity. Deciding refusal before touching anything
    // is what makes a refusal claim nothing: the old job keeps its key, its
    // generation, and an unrequested stop token.
    const bool superseded_queued =
        superseded && [&] {
          for (auto *queue : {&foreground, &background})
            for (const auto &job : *queue)
              if (job.id == *superseded) return true;
          return false;
        }();
    if (stopping || queued - (superseded_queued ? 1 : 0) >= limit)
      return std::nullopt;
    if (superseded) {
      for (auto *queue : {&foreground, &background})
        std::erase_if(*queue, [&](const Job &job) {
          return job.id == *superseded;
        });
      for (auto &slot : running)
        if (slot && slot->id == *superseded) slot->stop.request_stop();
      // Free an undrained result now rather than holding it until drain();
      // the generation fence still refuses it if a worker offers it later.
      std::erase_if(mailbox, [&](const Done &done) {
        return done.id == *superseded;
      });
    }
    const JobId id = next_id++;
    const uint64_t generation = key.empty() ? 0 : next_generation++;
    auto &queue = priority == Priority::Background ? background : foreground;
    queue.push_back({id, std::stop_source{}, std::move(run),
                     std::string(key), generation});
    if (!key.empty()) keyed[std::string(key)] = {id, generation};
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

  // Latest wins for a key, the complement of submit_keyed's first wins.
  // A pane switch replaces the pane's load instead of accumulating one
  // future per click: a superseded queued job never runs, a running one
  // gets its stop token requested, and an undrained result is dropped.
  // Every accepted keyed submission carries a fresh generation, and the
  // mailbox refuses any result whose generation is no longer the key's, so
  // A -> B -> A delivers only the last A (#587's envelope, carried here
  // rather than as a second mailbox). Results still arrive only through
  // drain() on the owner thread; call it once in an update system.
  //
  // submit_keyed and submit_replacing share one key table -- keys are not
  // namespaced by which function claimed them. submit_keyed on a live
  // replacing key returns that job's id and drops its own work, exactly as
  // it does for its own duplicates, and submit_replacing supersedes a live
  // submit_keyed job. Cancel and delivery free either kind of key, and
  // cancelling a superseded id cannot disturb its replacement. A capacity
  // refusal claims nothing and leaves the old job untouched, though a
  // superseded queued job hands its own queue slot to the replacement.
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
    for (auto *queue : {&foreground, &background})
      std::erase_if(*queue, [id](const Job &job) { return job.id == id; });
    for (auto &slot : running)
      if (slot && slot->id == id) slot->stop.request_stop();
    std::erase_if(mailbox, [id](const Done &done) { return done.id == id; });
    std::erase_if(keyed,
                  [id](const auto &entry) { return entry.second.id == id; });
  }

  size_t drain() {
    require_owner("drain");
    size_t pending;
    {
      std::lock_guard lock(mutex);
      pending = mailbox.size();
    }
    size_t delivered = 0;
    for (size_t taken = 0; taken < pending; taken++) {
      Done::Fn deliver;
      {
        std::lock_guard lock(mutex);
        if (mailbox.empty()) break;
        Done done = std::move(mailbox.front());
        mailbox.pop_front();
        if (!current(done.key, done.generation, done.id)) continue;
        const JobId id = done.id;
        deliver = std::move(done.deliver);
        std::erase_if(keyed, [id](const auto &entry) {
          return entry.second.id == id;
        });
      }
      deliver();
      delivered++;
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

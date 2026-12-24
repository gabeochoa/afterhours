#pragma once

// Decode the big images before the load step that needs them. A heightmap
// or colormap decode on the main thread stalls a level load even when the
// game already spreads its steps over frames, because one step is the
// decode. Start every path at the top of the load, take each where it is
// used, and the pool has been working in between.
//
// CPU only: decode_image, no GPU touched off the main thread. Uploading is
// texture_from_image at the call site, on the thread that owns the context.

#include "../image.h"
#include "jobs.h"

#include <condition_variable>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace afterhours {

class ImagePrefetch {
 public:
  explicit ImagePrefetch(jobs::Pool &pool) : pool_(pool) {}
  ImagePrefetch(const ImagePrefetch &) = delete;
  ImagePrefetch &operator=(const ImagePrefetch &) = delete;
  // Queued decodes are cancelled; one already running finishes into an
  // entry nobody holds. The pool must outlive this, and its shutdown is
  // what joins the workers.
  ~ImagePrefetch() { clear(); }

  // False when the pool refused the job. Starting a path already in flight
  // or ready is true and does nothing: two load steps naming the same
  // colormap should cost one decode.
  bool start(const std::filesystem::path &path, ImageLimits limits = {},
             jobs::Priority priority = jobs::Priority::Foreground) {
    const std::string key = path.string();
    std::shared_ptr<Entry> entry;
    {
      std::lock_guard lock(mutex_);
      if (entries_.contains(key)) return true;
      entry = std::make_shared<Entry>();
      entries_[key] = entry;
    }
    // The worker writes the shared entry itself rather than delivering
    // through the pool mailbox, because take() has to be able to wait and
    // the mailbox only moves when the owner drains it. The owner waiting
    // on a delivery only the owner can make is a deadlock with extra steps.
    auto id = pool_.submit(
        [entry, path, limits](std::stop_token stop) {
          std::optional<Image> image;
          if (!stop.stop_requested()) image = load_image(path, limits);
          {
            std::lock_guard lock(entry->mutex);
            entry->image = std::move(image);
            entry->done = true;
          }
          entry->ready.notify_all();
          return 0;
        },
        [](int) {}, priority);
    if (!id) {
      std::lock_guard lock(mutex_);
      entries_.erase(key);
      return false;
    }
    entry->job = *id;
    return true;
  }

  bool ready(const std::filesystem::path &path) const {
    const auto entry = find(path);
    if (!entry) return false;
    std::lock_guard lock(entry->mutex);
    return entry->done;
  }
  std::size_t pending() const {
    std::lock_guard lock(mutex_);
    return entries_.size();
  }

  // The decoded image, once. Waits for a decode in flight, decodes here
  // when the path was never started (a load step should not fail because
  // somebody forgot the prefetch list), and returns nothing for a file
  // that is missing or unreadable, which load_image already logged.
  std::optional<Image> take(const std::filesystem::path &path,
                            ImageLimits limits = {}) {
    std::shared_ptr<Entry> entry;
    {
      std::lock_guard lock(mutex_);
      const auto it = entries_.find(path.string());
      if (it != entries_.end()) {
        entry = it->second;
        entries_.erase(it);
      }
    }
    if (!entry) return load_image(path, limits);
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    // No worker will ever finish this. A deferred pool runs its queue on
    // drain, so drain before waiting rather than wait forever.
    pool_.drain();
#endif
    std::unique_lock lock(entry->mutex);
    entry->ready.wait(lock, [&] { return entry->done; });
    return std::move(entry->image);
  }

  // Teardown between levels. Does not wait: a decode already running
  // finishes into nothing, which is cheaper than joining a worker in the
  // middle of a 40 ms PNG.
  void clear() {
    std::map<std::string, std::shared_ptr<Entry>> dropped;
    {
      std::lock_guard lock(mutex_);
      dropped.swap(entries_);
    }
    for (const auto &[key, entry] : dropped)
      if (entry->job) pool_.cancel(entry->job);
  }

 private:
  struct Entry {
    std::mutex mutex;
    std::condition_variable ready;
    std::optional<Image> image;
    bool done = false;
    jobs::JobId job = 0;
  };
  std::shared_ptr<Entry> find(const std::filesystem::path &path) const {
    std::lock_guard lock(mutex_);
    const auto it = entries_.find(path.string());
    return it == entries_.end() ? nullptr : it->second;
  }
  jobs::Pool &pool_;
  mutable std::mutex mutex_;
  std::map<std::string, std::shared_ptr<Entry>> entries_;
};

} // namespace afterhours

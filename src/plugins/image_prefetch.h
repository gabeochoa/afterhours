#pragma once

// Decode images on a jobs::Pool before the load step that needs them.
// CPU only; call texture_from_image on the context thread.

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
  // The pool must outlive this; its shutdown joins any running decode.
  ~ImagePrefetch() { clear(); }

  // False if the pool refused; a path already held is a no-op.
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
    // Direct entry write: waiting on the owner-drained mailbox would deadlock.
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

  std::size_t pending() const {
    std::lock_guard lock(mutex_);
    return entries_.size();
  }

  // Waits if in flight; a path never started decodes here.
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
    // No worker exists; run the deferred queue before waiting.
    pool_.drain();
#endif
    std::unique_lock lock(entry->mutex);
    entry->ready.wait(lock, [&] { return entry->done; });
    return std::move(entry->image);
  }

  // Cancels queued decodes without waiting for running ones.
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
  jobs::Pool &pool_;
  mutable std::mutex mutex_;
  std::map<std::string, std::shared_ptr<Entry>> entries_;
};

} // namespace afterhours

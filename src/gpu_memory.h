#pragma once

// Nominal bytes the library is holding: format, mip chain, samples and
// renaming slots, keyed by backend id so re-recording replaces. Excludes
// driver padding, the swapchain, shaders, internal batches, models, capture
// staging, and consumer allocations. Bytes drop at unload, not at release.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace afterhours {

namespace gpu_ledger {

// Separate kinds: a renderbuffer can share a GL name with a texture.
enum class Resource { Texture, Renderbuffer, FontAtlas, Buffer };

struct Key {
  Resource resource;
  std::uint64_t id;
  bool operator==(const Key &) const = default;
};

struct KeyHash {
  std::size_t operator()(const Key &key) const {
    return std::hash<std::uint64_t>{}(key.id * 4 +
                                      static_cast<std::uint64_t>(key.resource));
  }
};

inline std::mutex &mutex() {
  static std::mutex m;
  return m;
}

inline std::unordered_map<Key, std::size_t, KeyHash> &entries() {
  static std::unordered_map<Key, std::size_t, KeyHash> live;
  return live;
}

inline void record(Resource resource, std::uint64_t id, std::size_t bytes) {
  if (id == 0 || bytes == 0)
    return;
  const std::lock_guard<std::mutex> lock(mutex());
  entries()[{resource, id}] = bytes;
}

inline void erase(Resource resource, std::uint64_t id) {
  if (id == 0)
    return;
  const std::lock_guard<std::mutex> lock(mutex());
  entries().erase({resource, id});
}

template <typename SurfaceBytes>
inline std::size_t mip_chain_bytes(int w, int h, int mips, SurfaceBytes surface) {
  std::size_t bytes = 0;
  for (int mip = 0; mip < std::max(1, mips); ++mip) {
    const int size = surface(std::max(w >> mip, 1), std::max(h >> mip, 1));
    if (size > 0) bytes += static_cast<std::size_t>(size);
  }
  return bytes;
}

inline void clear() {
  const std::lock_guard<std::mutex> lock(mutex());
  entries().clear();
}

} // namespace gpu_ledger

namespace graphics {

struct GpuMemory {
  std::size_t bytes = 0;
  std::size_t image_bytes = 0;
  std::size_t buffer_bytes = 0;
  std::size_t image_count = 0;
  std::size_t buffer_count = 0;
};

inline GpuMemory gpu_memory() {
  const std::lock_guard<std::mutex> lock(gpu_ledger::mutex());
  GpuMemory out;
  for (const auto &[key, bytes] : gpu_ledger::entries()) {
    out.bytes += bytes;
    if (key.resource == gpu_ledger::Resource::Buffer) {
      out.buffer_bytes += bytes;
      ++out.buffer_count;
    } else {
      out.image_bytes += bytes;
      ++out.image_count;
    }
  }
  return out;
}

inline std::size_t gpu_bytes_in_use() { return gpu_memory().bytes; }

inline std::size_t gpu_image_count() { return gpu_memory().image_count; }

} // namespace graphics

} // namespace afterhours

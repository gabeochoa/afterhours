#pragma once

// How many GPU bytes the library is holding (hanabi #126).
//
// A malloc instrument is blind to this: hanabi leaked 114 MB of textures over a
// rung where live heap moved 427 KB, and RSS is one page-granular number for
// the whole process that attributes nothing. Sokol was supposed to already
// count it and does not -- sg_stats counts objects, not bytes -- so this is a
// ledger kept at the create and destroy sites, keyed by the backend's own id so
// a second record for one object replaces the first instead of adding to it.
//
// What is in it: every texture, render target and font atlas afterhours
// creates, and the vertex buffers its drawing API creates, at the nominal size
// of the allocation. Nominal means the format, the whole mip chain, the sample
// count and sokol's renaming slots for a dynamic image -- a dynamic texture is
// two Metal textures, which is the single most surprising number here and the
// reason a caller's w*h*4 was out by more than a mip chain.
//
// What is not: driver row padding and MSAA compression, which no API here
// reports; the swapchain; shaders and pipelines; sokol_gl's and raylib's
// internal draw batches; models and meshes, whose buffers raylib owns and does
// not describe; capture staging, which lives inside one call; and anything a
// consumer allocated by calling sokol or raylib itself. So this is an
// attribution instrument with a stated edge, not the device's total. A leak in
// what the library creates moves it the instant the object is not freed, which
// is what a test gate needs.
//
// Bytes drop at unload, not when the driver gets around to releasing the object
// (sokol defers that; see unload_texture). That is when the caller stopped
// holding it, and a ledger that waited for garbage collection would need a
// frame to answer a question about a loop with no frame in it.

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace afterhours {

namespace gpu_ledger {

// Renderbuffer is its own kind because a raylib depth renderbuffer and a
// texture can carry the same GL name. FontAtlas is its own because sokol's
// fontstash keeps its image private and there is exactly one.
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

// Shutdown destroys what is left without going through the unloads, and ids
// from a dead context would otherwise be counted against the next one.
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

// Nominal bytes of the textures, render targets, font atlas and vertex buffers
// afterhours is holding. See gpu_memory.h for the edge: no driver padding, no
// swapchain, no models, nothing a consumer allocated itself. Zero on the none
// and PSX backends, which hold no GPU objects (PSX has its own VRAM budget).
inline std::size_t gpu_bytes_in_use() { return gpu_memory().bytes; }

// Live images: textures, render-target attachments, depth renderbuffers and
// the font atlas. A render target is two or three of these, which is the point
// of counting objects beside bytes.
inline std::size_t gpu_image_count() { return gpu_memory().image_count; }

} // namespace graphics

} // namespace afterhours

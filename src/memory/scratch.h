#pragma once

// Large buffers via anonymous mmap, so macOS returns the pages on free.
// A failed mapping throws: deallocate decides by size, so no heap fallback.

#include <cstddef>
#include <limits>
#include <new>
#include <vector>

#if defined(__APPLE__) || defined(__linux__)
#include <sys/mman.h>
#endif
#if defined(__APPLE__)
#include <malloc/malloc.h>
#elif defined(__linux__) && defined(__GLIBC__)
#include <malloc.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace afterhours::memory {

inline constexpr std::size_t scratch_mmap_threshold = 256 * 1024;

namespace detail {
inline bool scratch_uses_mapping(std::size_t bytes, std::size_t alignment) {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
  // Over-page alignment uses aligned new at every size.
  return bytes >= scratch_mmap_threshold && alignment <= 4096;
#else
  (void)bytes;
  (void)alignment;
  return false;
#endif
}
inline void *scratch_map(std::size_t bytes) {
#if defined(__APPLE__) || defined(__linux__)
  void *p = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANON, -1, 0);
  return p == MAP_FAILED ? nullptr : p;
#elif defined(_WIN32)
  return ::VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT,
                        PAGE_READWRITE);
#else
  (void)bytes;
  return nullptr;
#endif
}
inline void scratch_unmap(void *p, std::size_t bytes) {
#if defined(__APPLE__) || defined(__linux__)
  ::munmap(p, bytes);
#elif defined(_WIN32)
  (void)bytes;
  ::VirtualFree(p, 0, MEM_RELEASE);
#else
  (void)p;
  (void)bytes;
#endif
}
} // namespace detail

template <typename T> struct ScratchAllocator {
  using value_type = T;
  ScratchAllocator() noexcept = default;
  template <typename U>
  ScratchAllocator(const ScratchAllocator<U> &) noexcept {}

  T *allocate(std::size_t n) {
    if (n == 0) return nullptr;
    if (n > std::numeric_limits<std::size_t>::max() / sizeof(T))
      throw std::bad_array_new_length();
    const std::size_t bytes = n * sizeof(T);
    if (detail::scratch_uses_mapping(bytes, alignof(T))) {
      void *p = detail::scratch_map(bytes);
      if (!p) throw std::bad_alloc();
      return static_cast<T *>(p);
    }
    if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
      return static_cast<T *>(
          ::operator new(bytes, std::align_val_t(alignof(T))));
    else
      return static_cast<T *>(::operator new(bytes));
  }

  void deallocate(T *p, std::size_t n) noexcept {
    if (!p) return;
    const std::size_t bytes = n * sizeof(T);
    if (detail::scratch_uses_mapping(bytes, alignof(T))) {
      detail::scratch_unmap(p, bytes);
      return;
    }
    if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__)
      ::operator delete(p, bytes, std::align_val_t(alignof(T)));
    else
      ::operator delete(p, bytes);
  }

  template <typename U>
  bool operator==(const ScratchAllocator<U> &) const noexcept {
    return true;
  }
};

template <typename T>
using ScratchVector = std::vector<T, ScratchAllocator<T>>;

// Pressure relief where the platform has it; not a substitute for mmap.
inline bool trim_heap() {
#if defined(__APPLE__)
  malloc_zone_pressure_relief(nullptr, 0);
  return true;
#elif defined(__linux__) && defined(__GLIBC__)
  return malloc_trim(0) != 0;
#elif defined(_WIN32)
  return ::HeapCompact(::GetProcessHeap(), 0) != 0;
#else
  return false;
#endif
}

} // namespace afterhours::memory

#include <afterhours/src/memory/scratch.h>

#include <cstdint>
#include <cstdio>
#include <numeric>
#include <string>
#include <type_traits>

using namespace afterhours::memory;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
struct alignas(64) Wide { double v[8]; };
struct alignas(8192) Huge { char v[8192]; };

int main() {
  {
    ScratchVector<int> small(100, 7);
    check(std::accumulate(small.begin(), small.end(), 0) == 700, "small vector");
    ScratchVector<std::uint8_t> large(4 * 1024 * 1024);
    check(large.size() == 4u * 1024 * 1024, "large vector");
    check(reinterpret_cast<std::uintptr_t>(large.data()) % 4096 == 0,
          "a mapped allocation is page aligned");
    large.front() = 1;
    large.back() = 2;
    check(large.front() + large.back() == 3, "both ends writable");
    // Growth across the threshold, in both directions of the decision.
    ScratchVector<std::uint8_t> growing(1024, 3);
    growing.resize(2 * 1024 * 1024, 4);
    check(growing[0] == 3 && growing.back() == 4, "growth across the threshold");
    growing.shrink_to_fit();
    growing.clear();
    growing.shrink_to_fit();
    check(growing.empty(), "and back down");
  }
  {
    ScratchVector<Wide> wide(20000); // mapped, 64-byte aligned
    check(reinterpret_cast<std::uintptr_t>(wide.data()) % 64 == 0,
          "over-aligned mapped type keeps its alignment");
    ScratchVector<Wide> few(4);
    check(reinterpret_cast<std::uintptr_t>(few.data()) % 64 == 0,
          "and under the threshold");
    ScratchVector<Huge> huge(64); // past a small page: aligned new
    check(reinterpret_cast<std::uintptr_t>(huge.data()) % 8192 == 0,
          "alignment past a page is honoured, not rounded down");
  }
  {
    ScratchVector<std::string> words;
    for (int i = 0; i < 50000; ++i) words.push_back("word-" + std::to_string(i));
    check(words[49999] == "word-49999", "non-trivial type in mapped storage");
    ScratchVector<int> a(100000, 5);
    ScratchVector<int> b = std::move(a);
    check(b.size() == 100000 && b[99999] == 5, "move keeps the mapping");
  }
  check(ScratchAllocator<int>() == ScratchAllocator<double>(),
        "allocators compare equal across types");
  bool threw = false;
  try {
    ScratchAllocator<double> alloc;
    (void)alloc.allocate(std::numeric_limits<std::size_t>::max() / 4);
  } catch (const std::bad_array_new_length &) {
    threw = true;
  }
  check(threw, "a size that wraps is refused before it maps anything");
#if defined(__APPLE__)
  check(trim_heap(), "macOS has a pressure-relief call");
#else
  (void)trim_heap();
  check(true, "trim_heap answers either way");
#endif
  std::printf("scratch_memory_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}

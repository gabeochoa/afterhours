#include <afterhours/src/plugins/files.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
int main() {
#if defined(__EMSCRIPTEN__)
  check(true, "the browser proof owns this arm");
#else
  check(files::sync_persistent_storage(),
        "native storage is already durable");
  check(files::persistent_storage_synced(), "and says so at once");
  const std::vector<std::uint8_t> bytes{1, 2, 3};
  check(!files::download_bytes("save.bin", bytes),
        "no browser download to pretend at");
  check(!files::post_bytes("https://example.invalid/feedback", bytes),
        "and no silent network call");
#endif
  std::printf("web_storage_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}

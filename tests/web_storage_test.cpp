#include <afterhours/src/plugins/files.h>

#include <cassert>
#include <cstdio>
#include <vector>

int main() {
#ifndef __EMSCRIPTEN__
  using namespace afterhours;
  assert(files::sync_persistent_storage());
  assert(files::persistent_storage_synced());
  const std::vector<std::uint8_t> bytes{1, 2, 3};
  assert(!files::download_bytes("save.bin", bytes));
  assert(!files::post_bytes("https://example.invalid/feedback", bytes));
#endif
  std::printf("web_storage_test: pass\n");
}

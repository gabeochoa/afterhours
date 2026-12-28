#include <afterhours/src/plugins/image_prefetch.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

using namespace afterhours;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  const auto dir = std::filesystem::temp_directory_path() / "ah_prefetch_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  auto write_png = [&](const char *name, Color color, int size) {
    auto image = make_image(size, size, color);
    auto bytes = encode_image(*image);
    std::ofstream(dir / name, std::ios::binary)
        .write(reinterpret_cast<const char *>(bytes->data()),
               static_cast<std::streamsize>(bytes->size()));
    return dir / name;
  };
  const auto red = write_png("red.png", Color{255, 0, 0, 255}, 64);
  const auto blue = write_png("blue.png", Color{0, 0, 255, 255}, 32);
  std::ofstream(dir / "broken.png") << "not a png";

  jobs::Pool pool(2, 16);
  {
    ImagePrefetch prefetch(pool);
    check(prefetch.start(red), "starts");
    check(prefetch.start(red), "the same path again is one decode");
    check(prefetch.pending() == 1, "one entry");
    check(prefetch.start(blue), "second path");
    auto image = prefetch.take(red);
    check(image && image->width == 64 && image->pixel(3, 3).r == 255,
          "take waits and returns the decode");
    check(prefetch.pending() == 1, "taken once");
    auto again = prefetch.take(red);
    check(again && again->width == 64,
          "a path no longer held decodes here instead of failing");
    auto other = prefetch.take(blue);
    check(other && other->width == 32 && other->pixel(0, 0).b == 255,
          "entries do not cross");

    check(prefetch.start(dir / "broken.png"), "broken file queues");
    check(!prefetch.take(dir / "broken.png"),
          "and comes back as nothing, not a crash");
    check(prefetch.start(dir / "missing.png"), "missing queues");
    check(!prefetch.take(dir / "missing.png"), "missing is nothing");

    check(prefetch.start(red), "restart after take");
    prefetch.clear();
    check(prefetch.pending() == 0, "clear drops the level's decodes");
    check(prefetch.take(red).has_value(), "and the game can still load");
  }
  pool.shutdown();
  std::filesystem::remove_all(dir);
  std::printf("image_prefetch_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}

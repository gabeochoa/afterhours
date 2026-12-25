#define FMT_HEADER_ONLY
#include <fmt/format.h>

#define AFTER_HOURS_IMM_UI
#include "gallery_fixture.h"
#include <afterhours/src/plugins/gallery/capture.h>
#include <afterhours/ah.h>

#include <cstdio>
#include <filesystem>
#include <set>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

int main(int argc, char **argv) {
  gallery::Gallery screens = gallery_fixture::make_gallery();
  const std::filesystem::path out =
      argc > 1 ? argv[1]
               : std::filesystem::temp_directory_path() /
                     "afterhours_gallery_capture_test";
  std::filesystem::remove_all(out);
  std::vector<std::string> setups;

  gallery::CaptureOptions<ui::DefaultAction> options;
  options.output_dir = out;
  options.resolutions = {{1024, 640, "wide"}, {640, 480, "small"}};
  options.settle_frames = 4;
  options.tour = {
      {.screen = "seeded",
       .name = "seeded_first",
       .setup = [&](gallery::CaptureSetup<ui::DefaultAction> &) {
         setups.push_back("first");
       },
       .settle_frames = 2,
       .seed = 4242},
      {.screen = "buttons",
       .name = "navigator",
       .setup = [&](gallery::CaptureSetup<ui::DefaultAction> &setup) {
         setups.push_back("navigator");
         setup.navigator.open();
       },
       .seed = 7},
      {.screen = "missing"},
      {.screen = "seeded", .name = "seeded_again", .seed = 4242},
      {.screen = "entries", .seed = 99},
  };
  const auto results = gallery::capture_gallery(screens, options);

  CHECK(results.size() == 10);
  std::vector<std::string> order;
  for (const auto &result : results)
    if (result.label == "wide")
      order.push_back(result.name);
  CHECK(order == (std::vector<std::string>{"seeded_first", "navigator",
                                           "missing", "seeded_again",
                                           "entries"}));
  CHECK(setups == (std::vector<std::string>{"first", "navigator", "first",
                                            "navigator"}));
  CHECK(gallery_fixture::visits().size() == 8);
  CHECK(gallery_fixture::visits()[0] == "seeded");
  CHECK(gallery_fixture::visits()[1] == "buttons");
  CHECK(gallery_fixture::visits()[2] == "seeded");
  CHECK(gallery_fixture::seeds()[0] == 4242);
  CHECK(gallery_fixture::rolls()[0] == gallery_fixture::rolls()[2]);
  CHECK(gallery_fixture::rolls()[0] == gallery_fixture::rolls()[4]);

  int captured = 0;
  for (const auto &result : results) {
    if (result.screen == "missing") {
      CHECK(!result.ok);
      CHECK(result.error == "no such screen");
      continue;
    }
    CHECK(result.ok);
    raylib::Image image = raylib::LoadImage(result.file.string().c_str());
    CHECK(image.data != nullptr);
    CHECK(image.width == result.width);
    CHECK(image.height == result.height);
    if (image.data) {
      raylib::ImageFormat(&image, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
      std::set<std::uint32_t> colours;
      const auto *pixels = static_cast<const std::uint32_t *>(image.data);
      for (int i = 0; i < image.width * image.height; i += 997)
        colours.insert(pixels[i]);
      CHECK(colours.size() > 2);
      raylib::UnloadImage(image);
      ++captured;
    }
  }
  CHECK(captured == 8);
  printf("captures in %s\n", out.string().c_str());
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

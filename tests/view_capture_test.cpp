#include <afterhours/src/plugins/view_capture.h>

#include <cstdio>
#include <filesystem>
#include <string>

using namespace afterhours;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 128;
  config.height = 96;
  if (!graphics::init(config)) {
    std::printf("view_capture_test: headless init failed\n");
    return 1;
  }
  auto image = capture_view(512, 256, [] {
    draw_rectangle({0, 0, 256, 256}, Color{200, 40, 40, 255});
    draw_rectangle({256, 0, 256, 256}, Color{40, 80, 220, 255});
    draw_circle_v({512 - 40, 40}, 24, Color{255, 220, 90, 255});
  }, Color{10, 10, 10, 255});
  check(image && image->width == 512 && image->height == 256,
        "four times the window, exactly as asked");
  check(image && image->pixel(20, 20).r > 150, "left half is the red");
  check(image && image->pixel(300, 200).b > 150, "right half is the blue");
  check(image && image->pixel(472, 40).r > 200 && image->pixel(472, 40).g > 180,
        "a circle near the far corner survived the size");
  // Top and bottom are not swapped: the circle is up, not down.
  check(image && image->pixel(472, 220).b > 150, "readback is not flipped");

  check(!capture_view(0, 100, [] {}), "no width, no capture");
  check(!capture_view(100000, 100000, [] {}), "limits hold");
  check(!capture_view(64, 64, nullptr), "no draw, no capture");

  Camera3D camera{};
  camera.position = {0, 4, 10};
  camera.target = {0, 0, 0};
  camera.up = {0, 1, 0};
  camera.fovy = 50;
  const auto view = make_render_view(camera, 320, 180);
  int saw_w = 0;
  auto from_view = capture_view(view, [&](const RenderView &v) {
    saw_w = v.target_w;
    draw_rectangle({0, 0, 320, 180}, Color{30, 160, 90, 255});
  });
  check(from_view && from_view->width == 320 && saw_w == 320,
        "a RenderView brings its own size");

  const auto thumb = thumbnail(*image, 128, 128);
  check(thumb && thumb->width == 128 && thumb->height == 64,
        "thumbnail keeps aspect inside the box");
  check(thumb && thumb->pixel(10, 32).r > 150, "and the colours");
  check(thumbnail(*thumb, 512, 512)->width == 128, "never enlarged");
  {
    // Half opaque white, half transparent black: alpha weighting keeps
    // the white white instead of averaging in the black nobody can see.
    auto split = make_image(64, 64, Color{0, 0, 0, 0});
    for (int y = 0; y < 64; ++y)
      for (int x = 0; x < 32; ++x) draw_pixel(*split, x, y, Color{255,255,255,255});
    const auto small = thumbnail(*split, 1, 1);
    check(small && small->pixel(0,0).r == 255 && small->pixel(0,0).a == 128,
          "transparent black does not grey the thumbnail");
    // Checkerboard at pixel scale: a box filter sees grey, bilinear
    // would pick a colour.
    auto checks_img = gen_image_checked(64, 64, 64, 64, Color{0,0,0,255},
                                        Color{255,255,255,255});
    const auto grey = thumbnail(*checks_img, 4, 4);
    check(grey && grey->pixel(1,1).r > 110 && grey->pixel(1,1).r < 145,
          "every pixel in the box is averaged");
  }

  const auto dir = std::filesystem::temp_directory_path() / "ah_view_capture";
  std::filesystem::remove_all(dir);
  auto job = save_image_async(*image, dir / "nested" / "export.png");
  check(job.wait(), "async PNG written");
  const auto back = load_image(dir / "nested" / "export.png");
  check(back && back->width == 512 && back->pixel(20, 20).r > 150,
        "and reads back as the capture");
  std::filesystem::remove_all(dir);
  graphics::shutdown();
  std::printf("view_capture_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}

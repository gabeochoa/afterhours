#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>

#include <bitset>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <vector>

namespace g = afterhours::graphics;
using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  ++run;
  if (ok) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what);
}
static constexpr int W = 760, H = 300;
static const Color BG{18, 22, 30, 255}, INK{235, 240, 248, 255};
static const Color AMBER{245, 178, 64, 255}, TEAL{64, 200, 190, 255};

template <typename Draw> static std::vector<uint8_t> render(Draw draw) {
  g::begin_frame();
  g::clear_background(BG);
  draw();
  g::end_frame();
  auto shot = capture_render_texture_rgba(g::get_render_texture());
  return shot ? shot->pixels : std::vector<uint8_t>{};
}
static bool lit(const std::vector<uint8_t> &px, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * W + x) * 4;
  return px.size() > i && px[i] > 100;
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "rounded default mask";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  const RectangleType rect{60, 60, 180, 120};
  const auto by_default = render([&] { draw_rectangle_rounded(rect, 0.6f, 12, AMBER); });
  const auto explicit_all = render([&] {
    draw_rectangle_rounded(rect, 0.6f, 12, AMBER, std::bitset<4>().set());
  });
  const auto explicit_none = render([&] {
    draw_rectangle_rounded(rect, 0.6f, 12, AMBER, std::bitset<4>{});
  });
  check(!by_default.empty() && by_default == explicit_all,
        "no mask paints exactly the all-corners mask, pixel for pixel");
  check(!lit(by_default, 63, 63) && !lit(by_default, 236, 63) &&
            !lit(by_default, 63, 176) && !lit(by_default, 236, 176),
        "all four corners are cut");
  check(lit(by_default, 150, 120) && lit(by_default, 62, 120),
        "the middle and the straight edge are painted");
  check(lit(explicit_none, 63, 63) && lit(explicit_none, 236, 176),
        "asking for no corners still means square");

  const auto lines_default = render([&] { draw_rectangle_rounded_lines(rect, 0.6f, 12, INK); });
  const auto lines_all = render([&] {
    draw_rectangle_rounded_lines(rect, 0.6f, 12, INK, std::bitset<4>().set());
  });
  check(lines_default == lines_all, "the outline defaults the same way");
  const auto rotated_default = render([&] { draw_rectangle_rounded_rotated(rect, 0.6f, 12, AMBER); });
  check(rotated_default == explicit_all,
        "the rotated form defaults to all corners, no rotation");

  const auto scene = render([&] {
    draw_text("draw_rectangle_rounded  -  no mask given", 40, 28, 24, INK);
    draw_rectangle_rounded(RectangleType{40, 80, 200, 140}, 0.6f, 12, AMBER);
    draw_text("default: all corners", 52, 238, 20, INK);
    draw_rectangle_rounded(RectangleType{290, 80, 200, 140}, 0.6f, 12, TEAL,
                           std::bitset<4>{});
    draw_text("explicit empty: square", 298, 238, 20, INK);
    std::bitset<4> top;
    top.set(3);
    top.set(2);
    draw_rectangle_rounded(RectangleType{540, 80, 200, 140}, 0.6f, 12, AMBER, top);
    draw_rectangle_rounded_lines(RectangleType{540, 80, 200, 140}, 0.6f, 12, INK, top);
    draw_text("explicit top only", 566, 238, 20, INK);
  });
  check(lit(scene, 140, 150), "the scene rendered");
  if (const char *dir = std::getenv("SHOT_DIR")) {
    std::filesystem::create_directories(dir);
    raylib::Image img{const_cast<uint8_t *>(scene.data()), W, H, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    raylib::ExportImage(img, (std::filesystem::path(dir) /
                              "puzzle-rounded-corners.png").string().c_str());
  }
  g::shutdown();
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

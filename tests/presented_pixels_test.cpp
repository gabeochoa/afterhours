// What the frame actually presented. Headless here, because a test suite
// has no window: the target the backend presented to, snapshot at present
// rather than read back on demand. The check that matters is the one in
// the middle -- a second frame half drawn, and presented_pixels() still
// answering with the first. A fresh render would say the new colour, and
// a fresh render is what every other capture already gives you.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "../src/drawing_helpers.h"
#include "../src/graphics.h"
#include "../src/plugins/e2e_testing/command_handlers.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0, failures = 0;
static void check(bool ok, const char *what) {
  ++checks;
  if (!ok) { ++failures; std::printf("  FAIL: %s\n", what); }
}
static bool near(int a, int b, int tol = 8) { return std::abs(a - b) <= tol; }
static constexpr int W = 200, H = 120;
struct Px { int r, g, b; };
static Px at(const g::PresentedPixels &p, int x, int y) {
  const size_t i = (static_cast<size_t>(y) * p.width + x) * 4;
  return {p.rgba[i], p.rgba[i + 1], p.rgba[i + 2]};
}
static void paint(Color ground, Color card) {
  draw_rectangle(RectangleType{0, 0, W, H}, ground);
  draw_rectangle_rounded(RectangleType{30, 24, 140, 72}, 0.18f, 10, card,
                         std::bitset<4>().set());
  draw_rectangle(RectangleType{48, 44, 90, 10}, Color{235, 238, 245, 255});
  draw_rectangle(RectangleType{48, 66, 64, 10}, Color{150, 160, 185, 255});
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W; cfg.height = H; cfg.title = "presented pixels test";
  if (!g::init(cfg)) { std::printf("SKIP: headless init failed\n"); return 0; }

  const auto start = g::presented_count();
  g::begin_frame();
  paint(Color{20, 24, 40, 255}, Color{40, 48, 72, 255});
  g::end_frame();
  check(g::presented_count() == start + 1,
        "the count runs with capture off");
  check(!g::presented_pixels(), "and no pixels are kept for it");

  check(g::enable_presented_capture(true), "capture turns on");
  check(!g::presented_pixels(),
        "the frame already presented cannot be read back afterwards");
  g::begin_frame();
  paint(Color{18, 40, 44, 255}, Color{24, 92, 86, 255});
  g::end_frame();
  auto first = g::presented_pixels();
  check(first.has_value(), "a presented frame has pixels");
  if (!first) { g::shutdown(); return 1; }
  std::printf("  presented %dx%d count=%llu windowed=%d card=%d,%d,%d\n",
              first->width, first->height,
              static_cast<unsigned long long>(first->count),
              first->windowed ? 1 : 0, at(*first, 150, 80).r,
              at(*first, 150, 80).g, at(*first, 150, 80).b);
  check(first->width == W && first->height == H, "at the target's own size");
  check(first->rgba.size() == static_cast<size_t>(W) * H * 4,
        "RGBA, whole");
  check(first->count == g::presented_count() && first->presented_at > 0,
        "with its count and its time");
  check(!first->windowed, "and it says this was not a window");
  check(near(at(*first, 150, 80).g, 92), "the card that was presented");
  check(near(at(*first, 8, 8).g, 40), "on the ground that was presented");
  check(near(at(*first, 60, 49).r, 235), "top row first, not flipped");

  // Half a frame later, the answer is still the presented one.
  g::begin_frame();
  paint(Color{60, 18, 18, 255}, Color{170, 60, 40, 255});
  const auto during = g::presented_pixels();
  check(during && near(at(*during, 150, 80).g, 92),
        "a frame in progress does not change what was presented");
  g::end_frame();
  const auto second = g::presented_pixels();
  check(second && near(at(*second, 150, 80).r, 170),
        "and presenting it does");
  check(second && second->count == first->count + 1, "one frame on");
  check(second && second->presented_at >= first->presented_at,
        "and no earlier");

  const auto dir = std::filesystem::temp_directory_path() / "ah-presented-test";
  std::filesystem::remove_all(dir);
  check(g::save_presented_png(dir / "frame.png"), "the PNG writes");
  {
    std::ifstream in(dir / "frame.png", std::ios::binary);
    char magic[8] = {};
    in.read(magic, 8);
    check(static_cast<unsigned char>(magic[0]) == 0x89 && magic[1] == 'P' &&
              magic[2] == 'N' && magic[3] == 'G',
          "and is a PNG");
  }

  // The runner's verbs, with no host callback anywhere.
  {
    EntityCollection coll;
    Entity &e = coll.createEntity();
    testing::HandleScreenshotCommand handler(
        std::function<bool(const std::string &)>{});
    testing::PendingE2ECommand cmd;
    cmd.name = "screenshot_presented";
    cmd.args = {(dir / "from-script").string()};
    handler.for_each_with(e, cmd, 0.f);
    check(cmd.is_consumed() && cmd.succeeded(),
          "screenshot_presented needs no host callback");
    check(std::filesystem::exists(dir / "from-script.png"),
          "and a bare name is a PNG");

    testing::HandleWaitPresentedCommand wait;
    testing::PendingE2ECommand waiting;
    waiting.name = "wait_presented";
    waiting.args = {"2"};
    wait.for_each_with(e, waiting, 0.f);
    check(!waiting.is_consumed(), "wait_presented waits");
    g::begin_frame(); paint(Color{10, 10, 16, 255}, Color{50, 60, 90, 255}); g::end_frame();
    waiting.reset_retry();
    wait.for_each_with(e, waiting, 0.f);
    check(!waiting.is_consumed(), "one frame is not two");
    g::begin_frame(); paint(Color{10, 10, 16, 255}, Color{60, 70, 110, 255}); g::end_frame();
    waiting.reset_retry();
    wait.for_each_with(e, waiting, 0.f);
    check(waiting.is_consumed() && waiting.succeeded(),
          "two presented frames release it");
  }

  if (const char *shot = std::getenv("AH_SHOT_DIR")) {
    std::filesystem::create_directories(shot);
    g::begin_frame();
    paint(Color{16, 22, 38, 255}, Color{28, 110, 104, 255});
    draw_circle(168, 92, 16, Color{245, 180, 90, 255});
    g::end_frame();
    g::save_presented_png(std::filesystem::path(shot) / "presented.png");
  }

  check(g::enable_presented_capture(false), "capture turns off");
  check(!g::presented_pixels(), "and lets the frame go");
  std::filesystem::remove_all(dir);
  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}

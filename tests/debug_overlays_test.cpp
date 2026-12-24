// toss: debug overlays that don't require the UI plugin.
//
// There's no UI context and no entity below. A real terminal::Console runs
// real commands, a real profiling::Collector times real zones, and the two
// helpers draw what those produced over a scene on headless raylib. The
// assertion toss would care about most is the boring one: nothing outside
// the rectangle you gave them changes, long console lines included.
#define FMT_HEADER_ONLY
#define AFTERHOURS_ENABLE_PROFILING 1
#include <afterhours/src/plugins/debug_overlays.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

using namespace afterhours;
namespace {
int checks = 0, failures = 0;
void check(bool ok, const char *what) {
  ++checks;
  if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what); }
}
constexpr int W = 800, H = 460;
Color px(const RGBACapture &c, int x, int y) {
  const auto *p = &c.pixels[(static_cast<size_t>(y) * c.width + x) * 4];
  return {p[0], p[1], p[2], p[3]};
}
template <typename F> int count_in(const RGBACapture &c, RectangleType r, F f) {
  int n = 0;
  for (int y = int(r.y); y < int(r.y + r.height); ++y)
    for (int x = int(r.x); x < int(r.x + r.width); ++x)
      if (f(px(c, x, y))) ++n;
  return n;
}
void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir) return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img, (std::filesystem::path(dir) / name).string().c_str());
}
void draw_scene() {
  graphics::clear_background(Color{238, 196, 132, 255});
  draw_rectangle({0, 320, W, 140}, {196, 140, 92, 255});
  draw_circle(700, 80, 40, {255, 240, 190, 255});
  for (int i = 0; i < 8; ++i) {
    const float x = 60.f + i * 100.f, y = 350.f + (i % 3) * 24.f;
    draw_rectangle({x - 3, y - 44, 6, 46}, {74, 104, 62, 255});
    draw_circle(int(x), int(y - 56), 20, {96, 142, 76, 255});
  }
  draw_rectangle({0, 0, W, 40}, {52, 44, 38, 255});
  draw_text("SALT FLAT   day 14   water 3", 16, 10, 20, {246, 232, 200, 255});
}
} // namespace

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = W;
  config.height = H;
  if (!graphics::init(config)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  terminal::Console console;
  int plants = 3;
  console.add_command({"spawn", "Plant some shoots",
                       [&](terminal::Arguments args) {
                         plants += args.empty() ? 1 : std::stoi(args[0]);
                         return terminal::Result{"planted, " +
                                                 std::to_string(plants) +
                                                 " shoots in the salt now"};
                       }});
  console.add_command({"water", "Check the cistern", [](terminal::Arguments) {
                         return terminal::Result{"cistern has 3 days left"};
                       }});
  console.add_command({"where", "Print a very long path",
                       [](terminal::Arguments) {
                         return terminal::Result{
                             "/Users/somebody/Library/Application Support/"
                             "plant-the-wasteland/saves/slot-very-long-name/"
                             "world.json.and.then.some.more.of.it"};
                       }});
  for (int i = 0; i < 8; ++i) console.execute("water"); // push the tail along
  console.execute("spawn 4");
  console.execute("nonsense");
  console.execute("where");
  console.execute("help spawn");
  console.input = "spawn ";
  check(plants == 7 && console.output().size() > 12,
        "the console really ran its commands");

  auto busy = [](int micros) {
    const auto until = std::chrono::steady_clock::now() +
                       std::chrono::microseconds(micros);
    while (std::chrono::steady_clock::now() < until) {}
  };
  profiling::Collector collector({60, 16, 4, false});
  check(collector.start(), "collector recording");
  for (int frame = 0; frame < 36; ++frame) {
    {
      profiling::ScopedZone zone{"growth"};
      busy(1400);
    }
    {
      profiling::ScopedZone zone{"water_flow"};
      busy(700);
    }
    {
      profiling::ScopedZone zone{"draw_world", SystemPhase::Render};
      busy(2500);
    }
    collector.counter("plants", "", plants * 137);
    collector.end_frame(frame % 9 == 8 ? 21.5 : 11.0 + (frame % 5));
  }
  const auto collected = collector.snapshot();
  check(collected.systems.size() == 3 && collected.frame_ms.size() == 36,
        "snapshot carries the zones and the frames");
  check(collected.fps > 0 && collected.p99_ms > collected.p50_ms,
        "snapshot numbers are real ones");
  // The picture uses a snapshot with known numbers, because a shared Mac
  // running ten workers preempts a busy-wait and the collector honestly
  // reports zones that add up to more than the frame. The type and the
  // renderer are the real ones either way, and the collector above is what
  // proves they meet.
  profiling::Snapshot snapshot = collected;
  snapshot.systems = {
      {"draw_world", SystemPhase::Render, 0, 2.6, 2.5, 2.5, 3.1, 36, 0, {}},
      {"growth", SystemPhase::Update, 0, 1.4, 1.4, 1.4, 1.9, 36, 959, {}},
      {"water_flow", SystemPhase::Update, 0, 0.7, 0.7, 0.7, 1.1, 36, 959, {}},
      {"ui::layout", SystemPhase::Update, 0, 0.3, 0.3, 0.3, 0.6, 36, 0, {}},
  };

  const RectangleType console_rect{20, 60, 370, 330};
  const RectangleType profiler_rect{410, 60, 370, 330};
  auto rt = load_render_texture(W, H);
  auto render = [&](bool overlays) {
    begin_texture_mode(rt);
    draw_scene();
    if (overlays) {
      terminal::draw_console(console, console_rect);
      profiling::draw_profiler(snapshot, profiler_rect);
    }
    end_texture_mode();
    return capture_render_texture_rgba(rt);
  };
  auto before = render(false);
  auto after = render(true);
  check(before.has_value() && after.has_value(), "captured both frames");
  write_shot(*before, "before.png");
  write_shot(*after, "after.png");

  // Nothing outside the rects moved, which is what the long path is for.
  int changed_outside = 0, changed_inside = 0;
  auto in = [](RectangleType r, int x, int y) {
    return x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
  };
  for (int y = 0; y < H; ++y)
    for (int x = 0; x < W; ++x) {
      Color a = px(*before, x, y), b = px(*after, x, y);
      if (a.r == b.r && a.g == b.g && a.b == b.b) continue;
      (in(console_rect, x, y) || in(profiler_rect, x, y) ? changed_inside
                                                          : changed_outside)++;
    }
  auto light = [](Color p) { return p.r > 150 && p.g > 150 && p.b > 150; };
  auto reddish = [](Color p) { return p.r > 190 && p.g < 160 && p.b < 160; };
  auto bluish = [](Color p) { return p.b > 170 && p.r < 130; };
  const int console_ink = count_in(*after, console_rect, light);
  const int error_ink = count_in(*after, console_rect, reddish);
  const int profiler_ink = count_in(*after, profiler_rect, light);
  const int bars = count_in(*after, profiler_rect, bluish);
  std::printf("  changed inside %d outside %d | console ink %d error %d | "
              "profiler ink %d bars %d | %.0f fps p95 %.2f systems %zu\n",
              changed_inside, changed_outside, console_ink, error_ink,
              profiler_ink, bars, snapshot.fps, snapshot.p95_ms,
              snapshot.systems.size());
  check(changed_outside == 0, "not one pixel outside the rects changed");
  check(changed_inside > 100000, "the panels really painted");
  check(console_ink > 800, "console text rendered as glyphs");
  check(error_ink > 60, "the unknown command is drawn as an error");
  check(profiler_ink > 500, "profiler text rendered as glyphs");
  check(bars > 500, "frame and system bars drew");
  // The input line and its cursor sit at the bottom of the console panel.
  check(count_in(*after, {20, 350, 370, 40}, bluish) > 20,
        "cursor drawn after the input");
  check(px(*after, 400, 200).r == px(*before, 400, 200).r,
        "the gap between the panels is still the game");

  // Degenerate and empty states say something instead of crashing.
  begin_texture_mode(rt);
  draw_scene();
  terminal::Console empty;
  terminal::draw_console(empty, console_rect);
  profiling::draw_profiler(profiling::Snapshot{}, profiler_rect);
  terminal::draw_console(console, {10, 10, 0, 0});
  profiling::draw_profiler(snapshot, {10, 10, 40, 24});
  end_texture_mode();
  auto empty_shot = capture_render_texture_rgba(rt);
  check(empty_shot.has_value() &&
            count_in(*empty_shot, console_rect, light) < console_ink,
        "an empty console draws its hint, not the last frame's output");
  check(count_in(*empty_shot, profiler_rect,
                 [](Color p) { return p.r < 60 && p.g < 60; }) > 50000,
        "an empty snapshot still gets a panel");

  // A caller's own style is honoured, and hiding the input frees the row.
  debug_overlay::Style big;
  big.font_size = 24.f;
  big.background = {40, 16, 60, 255};
  begin_texture_mode(rt);
  draw_scene();
  terminal::draw_console(console, console_rect, big, false);
  end_texture_mode();
  auto styled = capture_render_texture_rgba(rt);
  check(px(*styled, 40, 80).b > 40 && px(*styled, 40, 80).r < 70,
        "caller style painted the panel");

  unload_render_texture(rt);
  graphics::shutdown();
  std::printf("debug_overlays_test %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}

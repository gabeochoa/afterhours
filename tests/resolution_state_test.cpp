// plant G3(d): resolution state a callback app owns.
//
// The letterbox maths already existed and was already exposed. What wasn't
// available without a singleton was anywhere to put the logical size, so
// content_viewport() answered "identity" and a callback app stretched.
// This drives window_manager::State with plain values, renders a logical
// scene once, and presents it both ways into a taller window.
#define FMT_HEADER_ONLY
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/plugins/window_manager.h>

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
bool near(float a, float b, float e = 0.6f) { return std::fabs(a - b) < e; }
Color px(const RGBACapture &c, int x, int y) {
  const auto *p = &c.pixels[(static_cast<size_t>(y) * c.width + x) * 4];
  return {p[0], p[1], p[2], p[3]};
}
void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir) return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img, (std::filesystem::path(dir) / name).string().c_str());
}
// The bounding box of the red disc: a circle that stopped being one is the
// whole complaint, so measure it rather than eyeballing it.
RectangleType disc_box(const RGBACapture &c) {
  int x0 = c.width, y0 = c.height, x1 = 0, y1 = 0;
  for (int y = 0; y < c.height; ++y)
    for (int x = 0; x < c.width; ++x) {
      Color p = px(c, x, y);
      if (p.r > 200 && p.g < 90 && p.b < 90) {
        x0 = std::min(x0, x); y0 = std::min(y0, y);
        x1 = std::max(x1, x); y1 = std::max(y1, y);
      }
    }
  return {float(x0), float(y0), float(x1 - x0 + 1), float(y1 - y0 + 1)};
}
constexpr int LW = 640, LH = 360; // the scene the game lays out in
constexpr int WW = 640, WH = 520; // a taller window than the scene
void draw_scene() {
  graphics::clear_background(Color{238, 196, 132, 255});
  draw_rectangle({0, 250, LW, 110}, {196, 140, 92, 255});
  draw_rectangle({0, 0, LW, 40}, {52, 44, 38, 255});
  draw_text("SALT FLAT   day 14   water 3", 16, 10, 20, {246, 232, 200, 255});
  draw_circle(320, 170, 70, {228, 48, 40, 255});
  draw_circle(320, 170, 52, {246, 226, 190, 255});
  draw_circle(320, 170, 34, {228, 48, 40, 255});
  for (int i = 0; i < 6; ++i) {
    const float x = 60.f + i * 108.f;
    draw_rectangle({x - 3, 288, 6, 46}, {74, 104, 62, 255});
    draw_circle(int(x), 272, 19, {96, 142, 76, 255});
  }
  draw_rectangle_outline({4, 4, LW - 8, LH - 8}, {38, 42, 54, 255}, 4.f);
}
} // namespace

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = WW;
  config.height = WH;
  if (!graphics::init(config)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  window_manager::State view{{LW, LH}};
  view.set_window(WW, WH);
  check(view.letterboxed(), "a taller window letterboxes");
  check(near(view.dest().width, 640) && near(view.dest().height, 360) &&
            near(view.dest().x, 0) && near(view.dest().y, 80),
        "dest is the logical scene centred with 80px bars");
  check(near(view.scale(), 1.f) && near(view.window_scale(), 1.f),
        "same width means no scaling");

  // The maths is the plugin's, not a copy: the value overload and the state
  // agree by construction, and viewport_test pins the singleton path.
  check(window_manager::content_viewport({LW, LH}, WW, WH).dest.y ==
            view.dest().y,
        "state runs through content_viewport");

  // Mapping, including the bar.
  auto centre = view.content_to_window(Vector2Type{320, 180});
  check(near(centre.x, 320) && near(centre.y, 260), "content centre in window");
  auto back = view.window_to_content(centre);
  check(near(back.x, 320) && near(back.y, 180), "and back again");
  check(view.contains({320, 260}) && !view.contains({320, 20}),
        "contains knows a bar when it sees one");
  check(!view.try_window_to_content({320, 20}).has_value(),
        "a click on a bar isn't a content point");
  check(view.try_window_to_content({320, 260}).has_value(),
        "a click on the scene is");
  check(near(view.window_to_content({10, 20}).y, 20),
        "the plain mapping still returns bar points unchanged, as the "
        "plugin always has");

  // Other shapes, and the degenerate ones.
  view.set_window(1000, 360);
  check(near(view.dest().x, 180) && near(view.dest().width, 640),
        "a wider window pillarboxes");
  view.set_window(1280, 720);
  check(!view.letterboxed() && near(view.scale(), 0.5f) &&
            near(view.window_scale(), 2.f),
        "matching aspect fills the window at 2x");
  auto rect = view.content_rect_to_window(RectangleType{10, 20, 100, 50});
  check(near(rect.x, 20) && near(rect.y, 40) && near(rect.width, 200) &&
            near(rect.height, 100),
        "rects scale with the scene");
  auto unrect = view.window_rect_to_content(rect);
  check(near(unrect.x, 10) && near(unrect.width, 100), "rect round trip");
  window_manager::State unset;
  unset.set_window(800, 600);
  check(!unset.letterboxed() && near(unset.scale(), 1.f) &&
            near(unset.window_to_content({123, 456}).x, 123),
        "no logical size is the identity, not a divide by zero");
  view.set_window(0, 0);
  check(near(view.dest().width, 0) && near(view.scale(), 1.f),
        "a zero window doesn't invent a scale");
  view.set_window(WW, WH);

  // Two states at once, which a singleton couldn't do.
  window_manager::State mini{{320, 320}, WW, WH};
  check(near(mini.dest().height, 520) && near(view.dest().height, 360),
        "two logical sizes coexist");

  // Pixels: the same logical render, stretched the old way and letterboxed.
  auto scene = load_render_texture(LW, LH);
  begin_texture_mode(scene);
  draw_scene();
  end_texture_mode();
  auto window = load_render_texture(WW, WH);
  const RectangleType src{0, 0, float(LW), -float(LH)};
  auto present = [&](RectangleType dest) {
    begin_texture_mode(window);
    graphics::clear_background(Color{16, 18, 24, 255});
    draw_texture_pro(scene.texture, src, dest, {0, 0}, 0.f,
                     {255, 255, 255, 255});
    end_texture_mode();
    return capture_render_texture_rgba(window);
  };
  auto before = present({0, 0, float(WW), float(WH)}); // no state: identity
  auto after = present(view.dest());
  check(before.has_value() && after.has_value(), "captured both presents");
  write_shot(*before, "before.png");
  write_shot(*after, "after.png");
  const auto stretched = disc_box(*before), kept = disc_box(*after);
  std::printf("  dest %.0fx%.0f at %.0f,%.0f  disc stretched %.0fx%.0f  "
              "disc letterboxed %.0fx%.0f at %.0f,%.0f\n",
              view.dest().width, view.dest().height, view.dest().x,
              view.dest().y, stretched.width, stretched.height, kept.width,
              kept.height, kept.x, kept.y);
  check(stretched.height > stretched.width + 40,
        "stretched, the disc really did stop being a circle");
  check(std::fabs(kept.width - kept.height) <= 2,
        "letterboxed, it's a circle again");
  check(near(kept.y, 80 + 100, 3), "disc landed inside the bars");
  check(px(*after, 320, 20).r < 40 && px(*after, 320, 500).r < 40,
        "bars are the clear colour, top and bottom");
  check(px(*before, 320, 20).r > 40 || px(*before, 10, 10).r > 40,
        "before had scene where the bar now is");
  // The mapping and the pixels agree, which is the point of sharing it.
  const auto disc_window = view.content_to_window(Vector2Type{320, 170});
  check(px(*after, int(disc_window.x), int(disc_window.y)).r > 200,
        "content_to_window points at the disc it claims to");

  unload_render_texture(scene);
  unload_render_texture(window);
  graphics::shutdown();
  std::printf("resolution_state_test %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}

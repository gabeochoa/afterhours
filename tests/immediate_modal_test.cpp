// plant G3(c): a modal over a real scene, driven by injected input.
//
// No entity, no UI context and no system manager anywhere below. The test
// draws a wasteland into a render texture, puts the modal over it on the
// real raylib backend, and then answers it the way a player would -- arrows,
// a mouse that moves and then doesn't, a click, Escape -- through the same
// injector the plugin's tests use.
#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/immediate_modal.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

using namespace afterhours;
namespace modal = afterhours::immediate_modal;
namespace inj = afterhours::testing::input_injector;

namespace {
int checks = 0, failures = 0;
void check(bool ok, const char *what) {
  ++checks;
  if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what); }
}
constexpr int W = 640, H = 400;

Color px(const RGBACapture &c, int x, int y) {
  const auto *p = &c.pixels[(static_cast<size_t>(y) * c.width + x) * 4];
  return {p[0], p[1], p[2], p[3]};
}
bool is(Color a, Color b) {
  return std::abs(int(a.r) - b.r) <= 2 && std::abs(int(a.g) - b.g) <= 2 &&
         std::abs(int(a.b) - b.b) <= 2;
}
int dark_in(const RGBACapture &c, RectangleType r) {
  int n = 0;
  for (int y = int(r.y); y < int(r.y + r.height); ++y)
    for (int x = int(r.x); x < int(r.x + r.width); ++x) {
      Color p = px(c, x, y);
      if (p.r < 90 && p.g < 90 && p.b < 110) ++n;
    }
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

// The game behind the prompt: sky, salt flat, a few plants and a HUD strip.
void draw_scene() {
  graphics::clear_background(Color{238, 196, 132, 255});
  draw_rectangle({0, 250, W, 150}, {196, 140, 92, 255});
  draw_rectangle({0, 250, W, 6}, {160, 108, 70, 255});
  draw_circle(540, 78, 42, {250, 226, 160, 255});
  draw_circle(540, 78, 32, {255, 240, 190, 255});
  for (int i = 0; i < 7; ++i) {
    const float x = 55.f + i * 92.f, y = 292.f + (i % 3) * 26.f;
    draw_rectangle({x - 3, y - 46, 6, 48}, {74, 104, 62, 255});
    draw_circle(int(x), int(y - 58), 20, {96, 142, 76, 255});
    draw_circle(int(x) - 14, int(y - 42), 13, {120, 166, 88, 255});
    draw_circle(int(x) + 15, int(y - 46), 12, {82, 126, 68, 255});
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
  testing::test_input::detail::test_mode = true;
  inj::reset_all();

  modal::Spec spec;
  spec.title = "Something is growing";
  spec.body = "A pale shoot came up through the salt overnight. It is "
              "drinking from the cistern, and the cistern only has three "
              "days left in it.";
  spec.choices = {"Water it", "Study it", "Leave it"};
  spec.cancel_choice = 2;
  const RectangleType bounds{0, 0, float(W), float(H)};
  const modal::Layout lay = modal::layout(spec, bounds);
  check(lay.choices.size() == 3, "three choice rects");
  check(lay.body_lines.size() >= 3, "body wrapped instead of running off");
  check(std::fabs(lay.panel.x + lay.panel.width / 2 - W / 2.f) < 1.f,
        "panel centred horizontally");
  check(lay.choices[0].x + lay.choices[0].width < lay.choices[1].x &&
            lay.choices[1].x + lay.choices[1].width < lay.choices[2].x,
        "choices sit in a row without overlapping");
  check(lay.choices[2].x + lay.choices[2].width <=
            lay.panel.x + lay.panel.width,
        "row stays inside the panel");

  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  draw_scene();
  end_texture_mode();
  auto before = capture_render_texture_rgba(rt);
  check(before.has_value(), "captured the scene alone");
  write_shot(*before, "before.png");

  modal::State state;
  auto frame = [&] {
    begin_texture_mode(rt);
    draw_scene();
    auto out = modal::row(state, spec, bounds);
    end_texture_mode();
    return out;
  };
  auto tap = [&](int key) {
    inj::set_key_down(key);
    inj::reset_frame(); // the press matures on the frame after injection
    auto out = frame();
    inj::set_key_up(key);
    inj::reset_frame();
    return out;
  };

  testing::test_input::set_mouse_position(8.f, 392.f); // parked, off-panel
  inj::reset_frame();
  auto out = frame();
  check(out.open() && state.selected == 0, "opens on the first choice");

  out = tap(keys::RIGHT);
  check(out.open() && state.selected == 1, "Right moves the selection");
  auto after = capture_render_texture_rgba(rt);
  check(after.has_value(), "captured the modal over the scene");
  write_shot(*after, "after.png");

  // Pixels, not draw calls.
  const auto &p = lay.panel;
  const modal::Style style;
  check(is(px(*after, int(p.x + 12), int(p.y + p.height - 12)), style.panel),
        "panel painted where the layout said");
  check(!is(px(*before, int(p.x + 12), int(p.y + p.height - 12)), style.panel),
        "the scene alone had no panel there");
  check(px(*after, 10, 200).r < px(*before, 10, 200).r - 80,
        "backdrop darkened the world behind it");
  const auto sel = lay.choices[1], other = lay.choices[0];
  check(is(px(*after, int(sel.x + 8), int(sel.y + 8)), style.selected),
        "selected choice is the selected colour");
  check(is(px(*after, int(other.x + 8), int(other.y + 8)), style.choice),
        "its neighbour isn't");
  const int title_ink =
      dark_in(*after, {p.x + 20, lay.title_y, p.width - 40, 34});
  const int body_ink = dark_in(
      *after, {p.x + 20, lay.body_y, p.width - 40,
               float(lay.body_lines.size()) * 26.f});
  std::printf("  panel %.0fx%.0f at %.0f,%.0f  body lines %zu  title ink %d  "
              "body ink %d  backdrop r %d -> %d\n",
              p.width, p.height, p.x, p.y, lay.body_lines.size(), title_ink,
              body_ink, px(*before, 10, 200).r, px(*after, 10, 200).r);
  check(title_ink > 300, "title actually rendered as glyphs");
  check(body_ink > 600, "body actually rendered as glyphs");

  // A moving mouse takes the selection; a parked one doesn't fight arrows.
  const auto third = lay.choices[2];
  testing::test_input::set_mouse_position(third.x + third.width / 2,
                                          third.y + third.height / 2);
  inj::reset_frame();
  frame();
  check(state.hovered == 2 && state.selected == 2, "hover selects");
  out = tap(keys::LEFT);
  check(state.selected == 1,
        "arrow wins over a cursor that hasn't moved since");
  out = tap(keys::ENTER);
  check(out.status == modal::Status::Chosen && out.choice == 1,
        "Enter returns Study it");

  // Wrap, click, Escape, and what a backdrop click doesn't do.
  state = {};
  testing::test_input::set_mouse_position(8.f, 392.f);
  inj::reset_frame();
  frame();
  tap(keys::LEFT);
  check(state.selected == 2, "Left from the first wraps to the last");
  tap(keys::TAB);
  check(state.selected == 0, "Tab walks the row too");

  testing::test_input::simulate_click(third.x + 20, third.y + 20);
  out = frame();
  check(out.status == modal::Status::Chosen && out.choice == 2,
        "clicking Leave it returns it, selection notwithstanding");
  inj::reset_frame();
  inj::reset_frame();

  testing::test_input::simulate_click(12.f, 200.f); // the world behind
  out = frame();
  check(out.open(), "a backdrop click doesn't answer the prompt by default");
  inj::reset_frame();
  inj::reset_frame();

  spec.dismiss_on_backdrop = true;
  testing::test_input::simulate_click(12.f, 200.f);
  out = frame();
  check(out.status == modal::Status::Cancelled && out.choice == 2,
        "asked for, light dismiss cancels to the cancel choice");
  inj::reset_frame();
  inj::reset_frame();
  spec.dismiss_on_backdrop = false;

  out = tap(keys::ESCAPE);
  check(out.status == modal::Status::Cancelled && out.choice == 2,
        "Escape cancels");
  spec.escape_cancels = false;
  out = tap(keys::ESCAPE);
  check(out.open(), "a modal that must be answered ignores Escape");

  // Callers with their own coordinates pass their own input.
  modal::State manual;
  begin_texture_mode(rt);
  draw_scene();
  auto mout = modal::row(manual, spec, bounds,
                         modal::Input{{third.x + 5, third.y + 5}, true});
  end_texture_mode();
  check(mout.choice == 2, "caller-supplied input hits the same rects");

  // Degenerate specs shouldn't crash or invent an answer.
  modal::State empty_state;
  begin_texture_mode(rt);
  auto eout = modal::row(empty_state, modal::Spec{.title = "Only a title"}, bounds,
                         modal::Input{{0, 0}, false, true, true, true, false});
  end_texture_mode();
  check(eout.open() && eout.layout.choices.empty(),
        "no choices means nothing to choose");

  unload_render_texture(rt);
  inj::reset_all();
  testing::test_input::detail::test_mode = false;
  graphics::shutdown();
  std::printf("immediate_modal_test %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}

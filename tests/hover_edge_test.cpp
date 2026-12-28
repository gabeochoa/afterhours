// Wordproc FR03b: a toolbar button is flat at rest, raised under the mouse
// and sunken under the press. The library had a bevel and a hover fill, but
// no way for the edge itself to follow the pointer, so classic chrome was
// hand-drawn or absent.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
constexpr Color FILL{192, 192, 192, 255};
constexpr Color LIGHT{255, 255, 255, 255};
constexpr Color DARK{64, 64, 64, 255};
constexpr Color HOVER_BLUE{0, 0, 200, 255};
constexpr Color PRESS_RED{200, 0, 0, 255};
constexpr Color BACK{0, 90, 90, 255};

ComponentConfig toolbar() {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(160), pixels(60)})
      .with_absolute_position(100, 100)
      .with_skip_grid_snap(true)
      .disable_rounded_corners()
      .with_custom_background(FILL)
      // The point of the combination: the edge moves, the colour does not.
      .with_skip_hover_override()
      .with_hover_bevel(BevelStyle::Raised, LIGHT, DARK, 2.f)
      .with_pressed_bevel(BevelStyle::Sunken, LIGHT, DARK, 2.f);
}
ComponentConfig bordered() {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(160), pixels(60)})
      .with_absolute_position(100, 100)
      .with_skip_grid_snap(true)
      .disable_rounded_corners()
      .with_custom_background(FILL)
      .with_skip_hover_override()
      .with_border(DARK, pixels(1))
      .with_hover_border(HOVER_BLUE, pixels(3))
      .with_pressed_border(PRESS_RED, pixels(3));
}

void point(ImmTestHarness &h, float x, float y, bool down) {
  h.context().mouse.pos = Vector2Type{x, y};
  h.context().mouse.left_down = down;
  ResolveHitTarget<ui_test::TestInputAction> sys;
  sys.context = &h.context();
  sys.resolve();
}
void draw_harness(ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
}
struct Frame {
  std::optional<RGBACapture> shot;
  Color pixel(int x, int y) const {
    const size_t i = (static_cast<size_t>(y) * shot->width + x) * 4;
    return {shot->pixels[i], shot->pixels[i + 1], shot->pixels[i + 2],
            shot->pixels[i + 3]};
  }
  bool is(int x, int y, Color c) const {
    const Color p = pixel(x, y);
    return p.r == c.r && p.g == c.g && p.b == c.b;
  }
};
enum class Pointer { Away, Hover, Pressed };
// One real button through the real hit resolver: hot and active are what
// ResolveHitTarget grants for this pointer, not ids the test wrote in.
Frame render(bool batched, ComponentConfig config, Pointer pointer,
             HighlightMode mode = HighlightMode::Split) {
  ImmTestHarness h;
  h.context().theme.highlight_mode = mode;
  h.begin_frame();
  auto b = button(h.context(), mk(h.root(), 0), config);
  h.layout_only();
  const auto rect = b.ent().get<UIComponent>().rect();
  CHECK(rect.x == 100.f && rect.y == 100.f && rect.width == 160.f &&
        rect.height == 60.f);
  if (pointer == Pointer::Away)
    point(h, 10, 10, false);
  else
    point(h, 180, 130, pointer == Pointer::Pressed);
  if (pointer != Pointer::Away) {
    CHECK(h.context().is_hot(b.ent().id));
    CHECK(h.context().is_active(b.ent().id) ==
          (pointer == Pointer::Pressed));
  }
  graphics::begin_frame();
  graphics::clear_background(BACK);
  draw_harness(h, batched);
  graphics::end_frame();
  Frame f{capture_render_texture_rgba(graphics::get_render_texture())};
  CHECK(f.shot.has_value());
  return f;
}
} // namespace

TEST(flat_raised_sunken_in_both_renderers) {
  std::vector<std::vector<unsigned char>> frames;
  for (bool batched : {false, true}) {
    const Frame rest = render(batched, toolbar(), Pointer::Away);
    CHECK(rest.is(180, 100, FILL)); // flat: no edge at rest
    CHECK(rest.is(180, 159, FILL));
    const Frame hover = render(batched, toolbar(), Pointer::Hover);
    CHECK(hover.is(180, 100, LIGHT)); // light catches the top
    CHECK(hover.is(100, 130, LIGHT));
    CHECK(hover.is(180, 159, DARK));
    CHECK(hover.is(259, 130, DARK));
    CHECK(hover.is(180, 130, FILL)); // skip_hover_override held the fill
    const Frame pressed = render(batched, toolbar(), Pointer::Pressed);
    // Active and hot at once, and pressed is the one that paints.
    CHECK(pressed.is(180, 100, DARK));
    CHECK(pressed.is(100, 130, DARK));
    CHECK(pressed.is(180, 159, LIGHT));
    CHECK(pressed.is(259, 130, LIGHT));
    frames.push_back(hover.shot->pixels);
    frames.push_back(pressed.shot->pixels);
  }
  // No text in these scenes, so the renderers owe each other every pixel.
  CHECK(frames[0] == frames[2]);
  CHECK(frames[1] == frames[3]);
}

TEST(border_states_cascade_per_edge) {
  for (bool batched : {false, true}) {
    CHECK(render(batched, bordered(), Pointer::Away).is(180, 100, DARK));
    const Frame hover = render(batched, bordered(), Pointer::Hover);
    CHECK(hover.is(180, 102, HOVER_BLUE));
    CHECK(hover.is(180, 103, FILL));
    CHECK(render(batched, bordered(), Pointer::Pressed).is(180, 102, PRESS_RED));

    // A hover border beside only a pressed bevel keeps its border while
    // pressed, the way CSS cascades; an empty pressed border removes it.
    ComponentConfig mixed = bordered();
    mixed.state_edges_for_write().pressed_border.reset();
    mixed.with_pressed_bevel(BevelStyle::Sunken, LIGHT, DARK, 2.f);
    CHECK(render(batched, mixed, Pointer::Pressed).is(180, 102, HOVER_BLUE));
    mixed.with_pressed_border(Border{});
    const Frame bare = render(batched, mixed, Pointer::Pressed);
    CHECK(bare.is(180, 100, DARK)); // the sunken bevel, no border over it
    CHECK(bare.is(180, 103, FILL));

    // Per-side state borders go through the same border value as resting
    // ones, so a top rule on hover is expressible.
    Border top;
    top.top = BorderSide{HOVER_BLUE, pixels(4), BorderStyle::Solid};
    ComponentConfig rule = toolbar();
    rule.state_edges.reset();
    rule.with_hover_border(top);
    const Frame ruled = render(batched, rule, Pointer::Hover);
    CHECK(ruled.is(180, 103, HOVER_BLUE));
    CHECK(ruled.is(180, 159, FILL));
  }
}

TEST(disabled_and_highlight_modes) {
  for (bool batched : {false, true}) {
    // The resolver still lets a disabled button be hot; the edge must not
    // react to it.
    ComponentConfig off = toolbar();
    off.with_disabled(true);
    const Frame disabled = render(batched, off, Pointer::Hover);
    CHECK(!disabled.is(180, 100, LIGHT));
    CHECK(disabled.pixel(180, 100).r == disabled.pixel(180, 130).r);

    // The ring is the only highlight here, so hover is suppressed with the
    // fill. A press is the most recent input by definition and still shows.
    const auto recent = HighlightMode::FollowsMostRecentInput;
    CHECK(render(batched, toolbar(), Pointer::Hover, recent).is(180, 100, FILL));
    CHECK(render(batched, toolbar(), Pointer::Pressed, recent).is(180, 100, DARK));
  }
}

TEST(no_state_edges_moves_nothing) {
  ComponentConfig plain = toolbar();
  plain.state_edges.reset();
  plain.with_bevel(BevelStyle::Raised, LIGHT, DARK, 2.f)
      .with_border(DARK, pixels(1));
  for (bool batched : {false, true}) {
    const auto rest = render(batched, plain, Pointer::Away).shot->pixels;
    CHECK(render(batched, plain, Pointer::Hover).shot->pixels == rest);
    CHECK(render(batched, plain, Pointer::Pressed).shot->pixels == rest);
  }
  // An override naming one slot keeps the other three.
  ComponentConfig base = toolbar().with_hover_border(HOVER_BLUE, pixels(2));
  base.apply_overrides_from(
      ComponentConfig{}.with_pressed_border(PRESS_RED, pixels(2)));
  CHECK(base.state_edges->hover_border.has_value());
  CHECK(base.state_edges->pressed_border.has_value());
  CHECK(base.state_edges->hover_bevel.has_value());
  CHECK(base.state_edges->pressed_bevel.has_value());
  // Clone-on-write: restyling a copy leaves the original alone.
  ComponentConfig original = toolbar();
  ComponentConfig copied = original;
  copied.with_hover_border(PRESS_RED, pixels(2));
  CHECK(!original.state_edges->hover_border.has_value());
  CHECK(copied.state_edges->hover_border.has_value());
}

TEST(screenshot) {
  // Hot and active name one widget each, so three states cannot coexist in
  // one frame of a real app. Each button below is its own real render with
  // its own pointer, composed into one capture. Nothing is faked at rest.
  graphics::begin_frame();
  graphics::clear_background(Color{0, 128, 128, 255});
  const auto label = [](ImmTestHarness &h, int i, const char *text, float x,
                        float y, float w, float size = 20.f) {
    div(h.context(), mk(h.root(), i),
        ComponentConfig{}
            .with_label(text)
            .with_size(ComponentSize{pixels(w), pixels(30)})
            .with_absolute_position(x, y)
            .with_skip_grid_snap(true)
            .with_transparent_bg()
            .with_custom_text_color(Color{20, 20, 20, 255})
            .with_font_size(pixels(size)));
  };
  {
    ImmTestHarness h;
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(720), pixels(520)})
            .with_absolute_position(40, 40)
            .with_skip_grid_snap(true)
            .disable_rounded_corners()
            .with_custom_background(Color{192, 192, 192, 255})
            .with_bevel(BevelStyle::Raised, LIGHT, DARK, 2.f));
    label(h, 1, "One button config. The pointer decides the edge.", 70, 66,
          660, 24.f);
    label(h, 2, "at rest: flat", 70, 122, 200);
    label(h, 3, "hover: raised", 310, 122, 200);
    label(h, 4, "pressed: sunken", 550, 122, 200);
    label(h, 5, "border at rest", 70, 282, 200);
    label(h, 6, "hover border", 310, 282, 200);
    label(h, 7, "pressed wins", 550, 282, 200);
    label(h, 8, "Each state is a separate real render: hot and active", 70,
          452, 660, 18.f);
    label(h, 9, "each name one widget, so they cannot coexist in a frame.",
          70, 482, 660, 18.f);
    h.layout_only();
    draw_harness(h, false);
  }
  const auto place = [](ComponentConfig c, float x, float y,
                        const char *text) {
    return c.with_size(ComponentSize{pixels(180), pixels(72)})
        .with_absolute_position(x, y)
        .with_label(text)
        .with_alignment(TextAlignment::Center)
        .with_custom_text_color(Color{10, 10, 10, 255})
        .with_font_size(pixels(24));
  };
  const auto big = [] {
    return toolbar()
        .with_hover_bevel(BevelStyle::Raised, LIGHT, DARK, 3.f)
        .with_pressed_bevel(BevelStyle::Sunken, LIGHT, DARK, 3.f);
  };
  const struct {
    ComponentConfig config;
    Pointer pointer;
    float cx, cy;
  } buttons[] = {
      {place(big(), 70, 160, "Save"), Pointer::Away, 0, 0},
      {place(big(), 310, 160, "Save"), Pointer::Hover, 400, 196},
      {place(big(), 550, 160, "Save"), Pointer::Pressed, 640, 196},
      {place(bordered(), 70, 320, "Open"), Pointer::Away, 0, 0},
      {place(bordered(), 310, 320, "Open"), Pointer::Hover, 400, 356},
      {place(bordered(), 550, 320, "Open"), Pointer::Pressed, 640, 356},
  };
  bool batched = false;
  for (const auto &item : buttons) {
    ImmTestHarness h;
    h.begin_frame();
    auto b = button(h.context(), mk(h.root(), 0), item.config);
    h.layout_only();
    if (item.pointer != Pointer::Away) {
      point(h, item.cx, item.cy, item.pointer == Pointer::Pressed);
      CHECK(h.context().is_hot(b.ent().id));
    }
    draw_harness(h, batched);
    batched = !batched; // the capture itself alternates renderers
  }
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::ofstream file("/tmp/wordproc-wp-fr03b-hover-edges.png",
                     std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size("/tmp/wordproc-wp-fr03b-hover-edges.png") >
        1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("hover edges");
  graphics::shutdown();
  return result;
}

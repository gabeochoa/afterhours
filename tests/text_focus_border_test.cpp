// Wordproc FR17: both text widgets wrote Border::all(accent, 2px) into the
// field on focus, so a sunken square field grew a modern accent outline the
// moment you clicked it. The bevel was worse -- it stayed on the wrapper,
// under an opaque field of the same size, and never painted at all.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <filesystem>
#include <fstream>
#include <functional>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
constexpr Color ACCENT{200, 0, 0, 255};
constexpr Color SECONDARY{40, 50, 70, 255};
constexpr Color WHITE_FILL{255, 255, 255, 255};
constexpr Color LIGHT{255, 255, 255, 255};
constexpr Color DARK{64, 64, 64, 255};
constexpr Color FOCUS_GREEN{0, 180, 0, 255};
constexpr Color BACK{0, 90, 90, 255};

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
  int count(int x0, int y0, int x1, int y1, Color c) const {
    int n = 0;
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x)
        n += is(x, y, c);
    return n;
  }
};
ComponentConfig plain(bool area) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(240), pixels(area ? 100 : 48)})
      .with_absolute_position(100, 100)
      .with_skip_grid_snap(true)
      .disable_rounded_corners()
      .with_font_size(pixels(18));
}
ComponentConfig sunken(bool area) {
  return plain(area)
      .with_custom_background(WHITE_FILL)
      .with_custom_text_color(Color{10, 10, 10, 255})
      .with_bevel(BevelStyle::Sunken, LIGHT, DARK, 2.f)
      .without_text_focus_border();
}
// Emit, lay out, focus the inner field the way a click would, emit again.
// One frame wouldn't do: the widget reads focus while it builds, and its
// font and padding come from the previous frame's height.
void build(ImmTestHarness &h, bool area, ComponentConfig config, bool focused,
           std::string &text) {
  const auto emit = [&] {
    h.begin_frame();
    if (area)
      imm::text_area(h.context(), mk(h.root(), 0), text, config);
    else
      imm::text_input(h.context(), mk(h.root(), 0), text, config);
    h.layout_only();
  };
  emit();
  emit();
  if (focused) {
    UIComponent *field = h.find(area ? "text_area_field" : "text_input_field");
    CHECK(field != nullptr);
    if (field) {
      CHECK(field->rect().x == 100.f || field->rect().y >= 90.f);
      h.context().set_focus(field->id, FocusSource::Pointer);
    }
    emit();
  }
}
Frame render(bool batched, bool area, ComponentConfig config, bool focused,
             const std::function<void(Theme &)> &style = {}) {
  ImmTestHarness h;
  auto &theme = h.context().theme;
  theme.accent = ACCENT;
  theme.secondary = SECONDARY;
  theme.focus_ring_thickness = 0.f; // the border is what's under test
  if (style)
    style(theme);
  std::string text = area ? "First line\nSecond line" : "hello";
  build(h, area, config, focused, text);
  UIComponent *field = h.find(area ? "text_area_field" : "text_input_field");
  CHECK(field != nullptr && field->rect().x == 100.f && field->rect().y == 100.f);
  graphics::begin_frame();
  graphics::clear_background(BACK);
  draw_harness(h, batched);
  graphics::end_frame();
  Frame f{capture_render_texture_rgba(graphics::get_render_texture())};
  CHECK(f.shot.has_value());
  return f;
}
} // namespace

TEST(default_is_exactly_the_border_both_widgets_hard_coded) {
  for (bool batched : {false, true})
    for (bool area : {false, true}) {
      const Frame rest = render(batched, area, plain(area), false);
      CHECK(!rest.is(220, 100, ACCENT));
      CHECK(rest.is(220, 101, SECONDARY)); // 1px resting border, then fill
      const Frame f = render(batched, area, plain(area), true);
      CHECK(f.is(220, 100, ACCENT));
      CHECK(f.is(220, 101, ACCENT));
      CHECK(f.is(220, 102, SECONDARY));
      CHECK(f.is(100, 120, ACCENT));
      const int bottom = area ? 199 : 147;
      CHECK(f.is(220, bottom, ACCENT));
    }
}

TEST(theme_and_field_can_each_state_the_border) {
  for (bool batched : {false, true})
    for (bool area : {false, true}) {
      const Frame themed = render(batched, area, plain(area), true, [](Theme &t) {
        t.text_focus_border_color = FOCUS_GREEN;
        t.text_focus_border_thickness = 4.f;
      });
      CHECK(themed.is(220, 103, FOCUS_GREEN));
      CHECK(themed.is(220, 104, SECONDARY));
      // The field wins over the theme, style included.
      ComponentConfig dotted = plain(area);
      dotted.with_text_focus_border(FOCUS_GREEN, pixels(3), BorderStyle::Dotted);
      const Frame f = render(batched, area, dotted, true, [](Theme &t) {
        t.text_focus_border_color = ACCENT;
        t.text_focus_border_thickness = 6.f;
      });
      const int ink = f.count(100, 100, 340, 101, FOCUS_GREEN);
      CHECK(ink > 80 && ink < 200);
      CHECK(f.count(100, 100, 340, 110, ACCENT) == 0);
      // A dotted theme reaches both widgets too.
      const Frame theme_dots =
          render(batched, area, plain(area), true, [](Theme &t) {
            t.text_focus_border_color = FOCUS_GREEN;
            t.text_focus_border_dotted = true;
          });
      const int dots = theme_dots.count(100, 100, 340, 101, FOCUS_GREEN);
      CHECK(dots > 80 && dots < 200);
    }
}

TEST(a_sunken_field_stays_sunken_under_focus) {
  for (bool batched : {false, true})
    for (bool area : {false, true}) {
      const int bottom = area ? 199 : 147;
      const Frame rest = render(batched, area, sunken(area), false);
      // Visible at all is half the fix: this bevel used to sit on the wrapper.
      CHECK(rest.is(220, 100, DARK));
      CHECK(rest.is(220, bottom, LIGHT));
      const Frame f = render(batched, area, sunken(area), true);
      CHECK(f.is(220, 100, DARK));
      CHECK(f.is(220, bottom, LIGHT));
      CHECK(f.count(96, 96, 344, 204, ACCENT) == 0);
      // Edge strips identical to rest. The caret inside is the state.
      for (int x = 100; x < 340; x += 17) {
        CHECK(f.pixel(x, 100).r == rest.pixel(x, 100).r);
        CHECK(f.pixel(x, bottom).r == rest.pixel(x, bottom).r);
      }
      // Thickness 0 in the theme is the app-wide spelling of the same thing.
      ComponentConfig bevelled = sunken(area);
      bevelled.text_focus_border.reset();
      const Frame off = render(batched, area, bevelled, true, [](Theme &t) {
        t.text_focus_border_thickness = 0.f;
      });
      CHECK(off.is(220, 100, DARK));
      CHECK(off.count(96, 96, 344, 204, ACCENT) == 0);
    }
}

TEST(disabled_does_not_focus_and_readonly_does) {
  for (bool area : {false, true}) {
    ComponentConfig disabled = plain(area);
    disabled.with_disabled(true);
    CHECK(render(false, area, disabled, true).count(100, 100, 340, 103, ACCENT) == 0);
    ComponentConfig readonly = plain(area);
    readonly.with_readonly();
    CHECK(render(false, area, readonly, true).is(220, 101, ACCENT));
  }
  ComponentConfig base;
  base.apply_overrides_from(
      ComponentConfig{}.with_text_focus_border(FOCUS_GREEN, pixels(3)));
  CHECK(base.text_focus_border.has_value());
  CHECK(base.text_focus_border->thickness.value == 3.f);
  // Off survives an override too, since it's a set value and not an absence.
  ComponentConfig off;
  off.apply_overrides_from(ComponentConfig{}.without_text_focus_border());
  CHECK(off.text_focus_border.has_value() && !off.text_focus_border->enabled());
}

TEST(screenshot) {
  graphics::begin_frame();
  graphics::clear_background(Color{0, 128, 128, 255});
  const auto label = [](ImmTestHarness &h, int i, const char *text, float x,
                        float y, float w, float size = 19.f) {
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
    label(h, 1, "Focus doesn't have to repaint the field", 70, 64, 660, 25.f);
    label(h, 2, "sunken, at rest", 70, 112, 320);
    label(h, 3, "sunken, focused: same edge", 430, 112, 320);
    label(h, 4, "default, at rest", 70, 222, 320);
    label(h, 5, "default, focused: 2px accent", 430, 222, 320);
    label(h, 6, "sunken text area, focused", 70, 332, 320);
    label(h, 7, "default text area, focused", 430, 332, 320);
    h.layout_only();
    draw_harness(h, false);
  }
  const struct {
    bool area, sunken_field, focused;
    float x, y;
  } items[] = {
      {false, true, false, 70, 146},  {false, true, true, 430, 146},
      {false, false, false, 70, 256}, {false, false, true, 430, 256},
      {true, true, true, 70, 366},    {true, false, true, 430, 366},
  };
  bool batched = true;
  for (const auto &item : items) {
    ImmTestHarness h;
    auto &theme = h.context().theme;
    theme.accent = Color{0, 70, 200, 255};
    theme.secondary = Color{47, 61, 80, 255};
    theme.focus_ring_thickness = 0.f;
    ComponentConfig config =
        (item.sunken_field ? sunken(item.area) : plain(item.area))
            .with_size(ComponentSize{pixels(300),
                                     pixels(item.area ? 150 : 56)})
            .with_absolute_position(item.x, item.y)
            .with_font_size(pixels(20));
    if (item.sunken_field)
      config.with_bevel(BevelStyle::Sunken, LIGHT, DARK, 3.f);
    else
      config.with_corner_radius(10.f)
          .with_rounded_corners(RoundedCorners().all_round());
    std::string text = item.area ? "The quick brown fox\njumps over the dog."
                                 : "Quarterly report";
    build(h, item.area, config, item.focused, text);
    draw_harness(h, batched);
    batched = !batched;
  }
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::ofstream file("/tmp/wordproc-wp-fr17-text-focus-border.png",
                     std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size("/tmp/wordproc-wp-fr17-text-focus-border.png") >
        1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("text focus border");
  graphics::shutdown();
  return result;
}

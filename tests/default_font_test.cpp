// default_font_test.cpp
// set_default_font replaces the library's bundled Roboto Regular wherever the
// library falls back to "no font": get_default_font, get_unset_font,
// draw_text, and the UI plugin's default and unset fonts. With no override
// set, the default is the bundled face (src/assets/fonts/Roboto-Regular.ttf),
// not raylib's built-in pixel font. No window: the font is a plain struct.

#include <cmath>
#include <cstdio>
#include <string>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/plugins/ui/component_init.h>
#include <afterhours/src/plugins/ui/imm_components.h>
#include <afterhours/src/plugins/ui/rendering.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

int main() {
  raylib::Font builtin = raylib::GetFontDefault();
  const raylib::Font unset = get_default_font();
  check(unset.glyphCount > 0, "unset, the default font is loaded");
  check(unset.glyphCount != builtin.glyphCount &&
            unset.baseSize != builtin.baseSize,
        "unset, the default is the bundled Roboto, not raylib's built-in "
        "font");
  check(get_unset_font().glyphCount == unset.glyphCount,
        "the unset font is the default font");

  raylib::Font mono{};
  mono.baseSize = 42;
  mono.glyphCount = 7;
  set_default_font(mono);
  check(get_default_font().baseSize == 42, "set_default_font replaces the default");
  check(get_unset_font().baseSize == 42, "the unset font follows it");
  check(load_font_for_string("", "missing.ttf").baseSize == 42,
        "a failed load_font_for_string hands back the set default");
  check(load_font_from_file_with_codepoints(nullptr, nullptr, 0).baseSize == 42,
        "a failed codepoint load hands back the set default");

  clear_default_font();
  check(get_default_font().glyphCount == unset.glyphCount,
        "clear_default_font restores the bundled default");

  const int expected_bundled = static_cast<int>(std::ceil(
      raylib::MeasureTextEx(get_default_font(), "Hello World", 24.f, 1.f).x));
  check(expected_bundled > 0, "bundled default measures Hello World");
  check(graphics::measure_text("Hello World", 24) == expected_bundled,
        "graphics measure_text matches MeasureTextEx with bundled default");
  raylib::Font custom = get_default_font();
  custom.baseSize = custom.baseSize * 2;
  set_default_font(custom);
  const int expected_custom = static_cast<int>(std::ceil(
      raylib::MeasureTextEx(get_default_font(), "Hello World", 24.f, 1.f).x));
  check(expected_custom != expected_bundled,
        "custom override changes the expected width");
  check(graphics::measure_text("Hello World", 24) == expected_custom,
        "graphics measure_text matches MeasureTextEx with custom override");
  clear_default_font();
  check(graphics::measure_text("Hello World", 24) == expected_bundled,
        "clear restores bundled measure_text");

  capture::enable();
  capture::clear();
  draw_text("hello", 0.f, 0.f, 20.f, Color{255, 255, 255, 255});
  check(capture::calls().size() == 1 &&
            capture::calls()[0].op == std::string("text") &&
            capture::calls()[0].text == std::string("hello"),
        "unset draw_text draws through the default font");
  set_default_font(mono);
  capture::clear();
  draw_text("hello", 0.f, 0.f, 20.f, Color{255, 255, 255, 255});
  check(capture::calls().size() == 1 &&
            get_default_font().baseSize == 42,
        "draw_text with an explicit override still uses that override");
  capture::clear();
  capture::disable();
  clear_default_font();

  // Leading ink overhang: Roboto's 'j' hooks left of the pen, so a
  // left-aligned label's pen moves right by that overhang and the ink
  // starts on the container edge instead of under the own-box scissor
  // (the old code added the unscaled bearing, putting the pen at 23 and
  // the ink at 22.5 in a box at x=24). The bearing scales with size.
  {
    const raylib::Font font = get_default_font();
    const float b16 = get_first_glyph_bearing(font, "justify", 16.f);
    const float b32 = get_first_glyph_bearing(font, "justify", 32.f);
    check(b16 < 0.f, "Roboto j ink hangs left of the pen");
    check(std::fabs(b32 - 2.f * b16) < 0.01f, "bearing scales with size");

    ui::FontManager fm;
    fm.load_font(ui::UIComponent::DEFAULT_FONT, font);
    const RectangleType box{24.f, 58.f, 300.f, 26.f};
    const auto jpos = ui::position_text_ex(
        fm, "justify", box, ui::TextAlignment::Left, Vector2Type{0.f, 0.f},
        16.f);
    check(std::fabs(jpos.rect.x + b16 - 24.f) < 0.01f,
          "j ink starts on the container edge");
    const auto hpos = ui::position_text_ex(
        fm, "Hello", box, ui::TextAlignment::Left, Vector2Type{0.f, 0.f},
        16.f);
    check(std::fabs(hpos.rect.x - 24.f) < 0.01f,
          "positive bearing is not added twice");
    const RectangleType narrow{24.f, 58.f, 20.f, 26.f};
    const auto cpos = ui::position_text_ex(
        fm, "justify", narrow, ui::TextAlignment::Center,
        Vector2Type{0.f, 0.f}, 16.f);
    check(cpos.rect.x + b16 >= 24.f - 0.01f,
          "centred clamp keeps j ink inside the box");
  }

  printf("default_font_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

// utf8_mask_test.cpp
// mask_char was optional<char>, so the mask every password field wants --
// a bullet, three bytes of UTF-8 -- could not be stored at all. Storing a
// string is the easy half; the caret, the selection band and the click
// mapping all treated a codepoint index as a byte offset, which a
// three-byte mask breaks in three different places.
//
// Real font and both renderers, headless. AH_MASK_SHOT=<path> dumps the
// bullet field beside the old '*' spelling.

#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/text_input/component.h>

#include <cstdlib>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace ti = afterhours::text_input;

namespace {
const Color kBg{236, 238, 242, 255};
const Color kInk{18, 22, 30, 255};
const std::string kBullet = "\xE2\x80\xA2"; // U+2022

// Password fields stacked with captions, so state, pixels and the PNG all
// come from the one scene a person would recognise.
struct Scene {
  ImmTestHarness h;
  std::string text;
  std::string second = "hunter2";
  ComponentConfig mask;
  Entity *area = nullptr;
  bool chrome = false;

  Scene(std::string t, ComponentConfig m)
      : text(std::move(t)), mask(std::move(m)) {}
  ComponentConfig config(float y, ComponentConfig m) {
    auto c = ComponentConfig{}
                 .with_size(ComponentSize{pixels(300), pixels(44)})
                 .with_absolute_position(40, y)
                 .with_font(UIComponent::DEFAULT_FONT, pixels(30))
                 .with_custom_background(Color{255, 255, 255, 255})
                 .with_custom_text_color(kInk);
    if (m.mask_char)
      c.with_mask_char(std::string_view(*m.mask_char));
    return c;
  }
  void caption(const char *s, float y, int key) {
    div(h.context(), mk(h.root(), key),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(420), pixels(26)})
            .with_absolute_position(40, y)
            .with_transparent_bg()
            .with_label(s)
            .with_font(UIComponent::DEFAULT_FONT, pixels(19))
            .with_custom_text_color(kInk)
            .with_alignment(TextAlignment::Left));
  }
  void frame() {
    h.begin_frame();
    if (chrome) {
      caption("with_mask_char(\"\\u2022\")", 42, 8);
      caption("with_mask_char('*') still works", 150, 9);
    }
    area = &imm::text_input(h.context(), mk(h.root(), 0), text,
                            config(74, mask))
                .ent();
    if (chrome)
      imm::text_input(h.context(), mk(h.root(), 1), second,
                      config(182, ComponentConfig{}.with_mask_char('*')));
    h.layout_only();
  }
  void frames(int n = 3) {
    for (int i = 0; i < n; i++)
      frame();
  }
  ti::HasTextInputState *state() {
    return area && area->has<ti::HasTextInputState>()
               ? &area->get<ti::HasTextInputState>()
               : nullptr;
  }
  Entity *named(const std::string &name) {
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        return e.get();
    return nullptr;
  }
  void focus() {
    if (Entity *f = named("text_input_field"))
      h.context().focus_id = f->id;
  }
  std::string shown() {
    Entity *f = named("text_input_field");
    return f && f->has<HasLabel>() ? f->get<HasLabel>().label : "<none>";
  }
  RGBACapture render(bool batched) {
    auto *fonts = EntityHelper::get_singleton_cmp<FontManager>();
    graphics::begin_frame();
    graphics::clear_background(kBg);
    if (batched)
      RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), *fonts, 0.f);
    else
      RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), *fonts, 0.f);
    graphics::end_frame();
    auto c = capture_render_texture_rgba(graphics::get_render_texture());
    return c ? *c : RGBACapture{};
  }
};

int dark_in(const RGBACapture &c, int x0, int y0, int x1, int y1) {
  int n = 0;
  for (int y = std::max(0, y0); y < std::min(y1, c.height); y++)
    for (int x = std::max(0, x0); x < std::min(x1, c.width); x++) {
      const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
      if (c.pixels[i] < 80 && c.pixels[i + 1] < 80 && c.pixels[i + 2] < 90)
        n++;
    }
  return n;
}

float bullets_w(size_t n) {
  std::string s;
  for (size_t i = 0; i < n; i++)
    s += kBullet;
  auto *fm = EntityHelper::get_singleton_cmp<FontManager>();
  return measure_text(fm->get_font(UIComponent::DEFAULT_FONT), s.c_str(),
                      30.f, 1.f)
      .x;
}

void dump_shot(const RGBACapture &c) {
  const char *path = std::getenv("AH_MASK_SHOT");
  if (!path || c.width == 0)
    return;
  RGBACapture out;
  out.width = 440;
  out.height = 280;
  out.pixels.resize(static_cast<size_t>(out.width) * out.height * 4);
  for (int y = 0; y < out.height; y++)
    for (int x = 0; x < out.width; x++)
      for (int k = 0; k < 4; k++)
        out.pixels[(static_cast<size_t>(y) * out.width + x) * 4 + k] =
            c.pixels[(static_cast<size_t>(y) * c.width + x) * 4 + k];
  raylib::Image img{out.pixels.data(), out.width, out.height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img, path);
}
} // namespace

// Bullets, painted by both renderers. A tofu box or a missing glyph would
// still be dark pixels, so the ink count is checked against what seven
// bullets should cost and the PNG gets read by a person as well.
TEST(a_bullet_mask_renders_in_both_renderers) {
  for (bool batched : {false, true}) {
    Scene s("hunter2", ComponentConfig{}.with_mask_char(kBullet));
    s.chrome = true;
    s.frames();
    CHECK(s.shown() ==
          kBullet + kBullet + kBullet + kBullet + kBullet + kBullet + kBullet);
    const RGBACapture img = s.render(batched);
    Entity *f = s.named("text_input_field");
    CHECK(f != nullptr && img.width > 0);
    if (!f)
      return;
    const RectangleType fr = f->get<UIComponent>().rect();
    const int ink = dark_in(img, int(fr.x) + 2, int(fr.y) + 2,
                            int(fr.x + fr.width) - 2, int(fr.y + fr.height) - 2);
    printf("    %s: bullet ink %d, seven bullets measure %.0fpx\n",
           batched ? "batched" : "immediate", ink, bullets_w(7));
    CHECK(ink > 70 && ink < 900); // seven dots, not seven boxes
    CHECK(bullets_w(7) > 40.f);     // the font has the glyph
    if (!batched)
      dump_shot(img);
  }
}

// One bullet per codepoint of the real text, however many bytes those
// codepoints take. Counting bytes here would leak the password's shape.
TEST(one_bullet_per_codepoint_not_per_byte) {
  Scene s("contrase\xC3\xB1" "a\xF0\x9F\x94\x91", // 11 codepoints, 15 bytes
          ComponentConfig{}.with_mask_char(kBullet));
  s.frames();
  CHECK(s.shown().size() == 11 * kBullet.size());
  CHECK(s.text.size() == 15);
}

TEST(the_caret_measures_bullets_not_bytes) {
  Scene s("hunter2", ComponentConfig{}.with_mask_char(kBullet));
  s.frames();
  s.focus();
  s.frames(); // select-on-focus happens here, not over the setup below
  auto *st = s.state();
  CHECK(st != nullptr);
  if (!st)
    return;
  st->clear_selection();
  st->cursor_position = 0;
  st->scroll_offset_x = 0.f;
  s.frames();
  Entity *caret = s.named("cursor");
  CHECK(caret != nullptr);
  if (!caret)
    return;
  const float x0 = caret->get<UIComponent>().rect().x;
  st->cursor_position = s.text.size();
  s.frames();
  caret = s.named("cursor");
  const float x1 = caret->get<UIComponent>().rect().x;
  printf("    caret travelled %.0fpx for %.0fpx of bullets\n", x1 - x0,
         bullets_w(7));
  // The byte-index bug would have moved it by two bullets and a bit.
  CHECK(std::fabs((x1 - x0) - bullets_w(7)) < 3.f);
}

TEST(the_selection_band_covers_the_bullets_it_selected) {
  Scene s("hunter2", ComponentConfig{}.with_mask_char(kBullet));
  s.frames();
  s.focus();
  s.frames(); // select-on-focus happens here, not over the setup below
  auto *st = s.state();
  CHECK(st != nullptr);
  if (!st)
    return;
  st->selection_anchor = 1;
  st->cursor_position = 5; // four bullets
  st->scroll_offset_x = 0.f;
  s.frames();
  Entity *band = s.named("selection");
  CHECK(band != nullptr);
  if (band) {
    const float w = band->get<UIComponent>().rect().width;
    printf("    band %.0fpx, four bullets %.0fpx\n", w,
           bullets_w(5) - bullets_w(1));
    CHECK(std::fabs(w - (bullets_w(5) - bullets_w(1))) < 3.f);
  }
}

// Clicks come back through the same mapping. Passing the bullet byte
// offset off as a codepoint index used to land three times too far along.
TEST(clicks_through_bullets_land_on_real_bytes) {
  Scene s("contrase\xC3\xB1" "a", ComponentConfig{}.with_mask_char(kBullet));
  s.frames();
  Entity *f = s.named("text_input_field");
  auto *st = s.state();
  CHECK(f != nullptr && st != nullptr && f->has<HasClickListener>());
  if (!f || !st)
    return;
  const RectangleType fr = f->get<UIComponent>().rect();
  s.h.context().mouse.pos = {fr.x + fr.width - 2.f, fr.y + fr.height / 2};
  f->get<HasClickListener>().cb(*f);
  CHECK(st->cursor_position == s.text.size());
  CHECK(ti::insert_char(*st, '!'));
  CHECK(st->text() == std::string("contrase\xC3\xB1" "a!"));

  // And a click just past the first bullet or two stays near the start.
  st->last_click_time = -1.f;
  s.h.context().mouse.pos = {fr.x + f->get<UIComponent>().computed_padd[Axis::left] + bullets_w(2),
                             fr.y + fr.height / 2};
  f->get<HasClickListener>().cb(*f);
  CHECK(st->cursor_position <= 3);
}

TEST(the_old_char_spelling_keeps_working) {
  Scene s("hunter2", ComponentConfig{}.with_mask_char('*'));
  s.frames();
  CHECK(s.shown() == "*******");
  // Overrides carry the string through, same as they carried the char.
  ComponentConfig base;
  base.apply_overrides_from(ComponentConfig{}.with_mask_char(kBullet));
  CHECK(base.mask_char.has_value() && *base.mask_char == kBullet);
}

TEST(the_setter_keeps_one_cluster_and_refuses_junk) {
  ComponentConfig two;
  two.with_mask_char(kBullet + kBullet);
  CHECK(two.mask_char.has_value() && *two.mask_char == kBullet);

  // A combining sequence stays one mask rather than losing its accent.
  ComponentConfig cluster;
  cluster.with_mask_char(std::string("e\xCC\x81") + "x");
  CHECK(cluster.mask_char.has_value() && *cluster.mask_char == "e\xCC\x81");

  ComponentConfig bad;
  bad.with_mask_char(std::string("\xFF\xFE"));
  CHECK(bad.mask_char.has_value() && *bad.mask_char == "\xEF\xBF\xBD");

  ComponentConfig cleared;
  cleared.with_mask_char(kBullet).with_mask_char("");
  CHECK(!cleared.mask_char.has_value());
  ComponentConfig nul;
  nul.with_mask_char('*').with_mask_char('\0');
  CHECK(!nul.mask_char.has_value());

  Scene s("plain", ComponentConfig{});
  s.frames();
  CHECK(s.shown() == "plain");
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  auto &fonts_entity = EntityHelper::createPermanentEntity();
  auto &fonts = fonts_entity.addComponent<FontManager>();
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  EntityHelper::registerSingleton<FontManager>(fonts_entity);
  auto &cache = fonts_entity.addComponent<TextMeasureCache>();
  cache.set_measure_function([](std::string_view text,
                                std::string_view font_name, float font_size,
                                float spacing) {
    auto *fm = EntityHelper::get_singleton_cmp<FontManager>();
    return measure_text(fm->get_font(std::string(font_name)),
                        std::string(text).c_str(), font_size, spacing);
  });
  EntityHelper::registerSingleton<TextMeasureCache>(fonts_entity);
  const int result = ui_test::run_registered_tests("utf8 mask");
  graphics::shutdown();
  return result;
}

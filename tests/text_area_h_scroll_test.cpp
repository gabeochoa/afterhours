
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace ti = afterhours::text_input;

namespace {
const std::string kLong =
    "const float offset = measure(the_widest_row) + margin - viewport; "
    "// the end of this line has to be reachable";
const Color kBg{236, 238, 242, 255};
const Color kInk{18, 22, 30, 255};

ComponentConfig area_config(bool wrap = false) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(360), pixels(96)})
      .with_absolute_position(40, 90)
      .with_font(UIComponent::DEFAULT_FONT, pixels(20))
      .with_line_height(pixels(24))
      .with_word_wrap(wrap)
      .with_custom_background(Color{255, 255, 255, 255})
      .with_custom_text_color(kInk);
}

struct Scene {
  ImmTestHarness h;
  std::string text;
  Entity *area = nullptr;
  bool wrap = false;

  explicit Scene(std::string t) : text(std::move(t)) {}
  void frame() {
    h.begin_frame();
    area = &text_area(h.context(), mk(h.root(), 0), text, area_config(wrap))
                .ent();
    h.layout_only();
  }
  void frames(int n = 2) {
    for (int i = 0; i < n; i++)
      frame();
  }
  ti::HasTextAreaState *state() {
    return area && area->has<ti::HasTextAreaState>()
               ? &area->get<ti::HasTextAreaState>()
               : nullptr;
  }
  Entity *named(const std::string &name) {
    Entity *found = nullptr;
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        found = e.get();
    return found;
  }
  void focus() {
    if (Entity *f = named("text_area_field"))
      h.context().focus_id = f->id;
  }
  void wheel(float dx, float dy, bool shift = false) {
    Entity *f = named("text_area_field");
    if (!f)
      return;
    const RectangleType r = f->get<UIComponent>().rect();
    h.context().mouse.pos = {r.x + r.width / 2, r.y + r.height / 2};
    testing::test_input::detail::test_mode = true;
    testing::input_injector::reset_all();
    if (shift)
      testing::input_injector::set_key_held(keys::LEFT_SHIFT);
    testing::input_injector::set_mouse_wheel(dx, dy);
    frame();
    testing::input_injector::reset_all();
    testing::test_input::detail::test_mode = false;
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

}

TEST(the_view_follows_the_caret_to_the_end_of_a_long_line) {
  for (bool batched : {false, true}) {
    Scene s(kLong + "\nsecond line, also unwrapped, it scrolls together with the first one here");
    s.frames();
    auto *st = s.state();
    CHECK(st != nullptr);
    if (!st)
      return;
    s.focus();
    st->cursor_position = kLong.size();
    st->cursor_blink_timer = 0.f;
    s.frames();

    Entity *field = s.named("text_area_field");
    Entity *caret = s.named("text_area_cursor");
    CHECK(field != nullptr && caret != nullptr);
    if (!field || !caret)
      return;
    const RectangleType fr = field->get<UIComponent>().rect();
    CHECK(st->scroll_offset_x > 200.f);
    const RectangleType cr = caret->get<UIComponent>().rect();
    CHECK(cr.x >= fr.x && cr.x + cr.width <= fr.x + fr.width);
    Entity *row = s.named("text_area_line");
    CHECK(row != nullptr && row->has<HasLabel>());
    if (row && row->has<HasLabel>())
      CHECK_APPROX(row->get<HasLabel>().text_x_offset, -st->scroll_offset_x);

    const RGBACapture img = s.render(batched);
    CHECK(img.width > 0);
    const int inside = dark_in(img, int(fr.x) + 2, int(fr.y) + 2,
                               int(fr.x + fr.width) - 2, int(fr.y + fr.height) - 2);
    const int right = dark_in(img, int(fr.x + fr.width) + 2, int(fr.y),
                              int(fr.x + fr.width) + 120, int(fr.y + fr.height));
    const int left = dark_in(img, int(fr.x) - 38, int(fr.y), int(fr.x) - 2,
                             int(fr.y + fr.height));

    CHECK(inside > 300);
    CHECK(right == 0);   // and the clip still owns the edges
    CHECK(left == 0);
  }
}

TEST(home_and_end_carry_the_view_with_them) {
  Scene s(kLong);
  s.frames();
  s.focus();
  auto *st = s.state();
  CHECK(st != nullptr);
  if (!st)
    return;
  s.h.context().last_action = ui_test::TestInputAction::TextEnd;
  s.frame();
  s.h.context().last_action = ui_test::TestInputAction::None;
  s.frames();
  CHECK(st->cursor_position == kLong.size());
  const float at_end = st->scroll_offset_x;
  CHECK(at_end > 0.f);
  s.frames(3);
  CHECK_APPROX(st->scroll_offset_x, at_end);

  s.h.context().last_action = ui_test::TestInputAction::TextHome;
  s.frame();
  s.h.context().last_action = ui_test::TestInputAction::None;
  s.frames();
  CHECK(st->cursor_position == 0);
  CHECK_APPROX(st->scroll_offset_x, 0.f);
}

TEST(typing_past_the_edge_scrolls_with_the_caret) {
  Scene s(kLong);
  s.frames();
  s.focus();
  auto *st = s.state();
  CHECK(st != nullptr);
  if (!st)
    return;
  st->cursor_position = kLong.size();
  s.frames();
  const float before = st->scroll_offset_x;
  testing::test_input::detail::test_mode = true;
  testing::input_injector::reset_all();
  for (char c : std::string(" plus more"))
    testing::test_input::push_char(c);
  s.frame();
  testing::input_injector::reset_all();
  testing::test_input::detail::test_mode = false;
  CHECK(s.text.size() == kLong.size() + 10);
  CHECK(st->scroll_offset_x > before + 40.f);
}

TEST(the_wheel_scrolls_sideways_and_shift_wheel_agrees) {
  Scene s(kLong + "\na\nb\nc\nd\ne\nf\ng\nh");
  s.frames();
  auto *st = s.state();
  CHECK(st != nullptr);
  if (!st)
    return;
  st->cursor_position = 0;
  s.frames();
  s.wheel(-2.f, 0.f);
  CHECK_APPROX(st->scroll_offset_x, 48.f);
  CHECK_APPROX(st->scroll_offset_y, 0.f);
  s.frames(3);
  CHECK_APPROX(st->scroll_offset_x, 48.f);

  s.wheel(0.f, -1.f, true);
  CHECK_APPROX(st->scroll_offset_x, 72.f);
  CHECK_APPROX(st->scroll_offset_y, 0.f);

  s.wheel(0.f, -1.f);
  CHECK_APPROX(st->scroll_offset_x, 72.f);
  CHECK(st->scroll_offset_y > 0.f);

  s.wheel(-999.f, 0.f);
  const float maxed = st->scroll_offset_x;
  CHECK(maxed > 72.f);
  s.wheel(-999.f, 0.f);
  CHECK_APPROX(st->scroll_offset_x, maxed);
  s.wheel(999.f, 0.f);
  CHECK_APPROX(st->scroll_offset_x, 0.f);
}

TEST(clicks_and_selection_agree_with_the_scroll) {
  Scene s(kLong);
  s.frames();
  s.focus();
  auto *st = s.state();
  CHECK(st != nullptr);
  if (!st)
    return;
  st->cursor_position = kLong.size();
  s.frames();
  CHECK(st->scroll_offset_x > 0.f);
  Entity *field = s.named("text_area_field");
  CHECK(field != nullptr && field->has<HasClickListener>());
  if (!field)
    return;
  const RectangleType fr = field->get<UIComponent>().rect();
  s.h.context().mouse.pos = {fr.x + 10.f, fr.y + 14.f};
  field->get<HasClickListener>().cb(*field);
  CHECK(st->cursor_position > 40);
  CHECK(st->cursor_position < kLong.size());

  st->selection_anchor = kLong.size() - 24;
  st->cursor_position = kLong.size();
  s.frames();
  Entity *band = s.named("text_area_selection");
  CHECK(band != nullptr);
  if (band) {
    const RectangleType br = band->get<UIComponent>().rect();
    CHECK(br.x >= fr.x - 1.f && br.x + br.width <= fr.x + fr.width + 1.f);
    CHECK(br.width > 100.f);
  }
  st->selection_anchor = 0;
  s.frames();
  CHECK(s.named("text_area_selection") != nullptr);
}

TEST(a_caret_scrolled_out_of_view_is_not_painted_at_the_edge) {
  Scene s(kLong);
  s.frames();
  s.focus();
  auto *st = s.state();
  CHECK(st != nullptr);
  if (!st)
    return;
  st->cursor_position = 0;
  s.frames();
  s.wheel(-20.f, 0.f);
  s.frames();
  Entity *field = s.named("text_area_field");
  CHECK(field != nullptr);
  if (!field)
    return;
  bool caret_in_tree = false;
  for (EntityID id : field->get<UIComponent>().children) {
    auto e = UICollectionHolder::getEntityForID(id);
    if (e.valid() && e.asE().has<UIComponentDebug>() &&
        e.asE().get<UIComponentDebug>().name() == "text_area_cursor")
      caret_in_tree = true;
  }
  CHECK(!caret_in_tree);
}

TEST(wrapping_on_never_scrolls_sideways) {
  Scene s(kLong);
  s.wrap = true;
  s.frames();
  s.focus();
  auto *st = s.state();
  CHECK(st != nullptr);
  if (!st)
    return;
  st->cursor_position = kLong.size();
  s.frames();
  s.wheel(-5.f, 0.f, true);
  CHECK_APPROX(st->scroll_offset_x, 0.f);

  s.wrap = false;
  st->cursor_position = kLong.size();
  st->scroll_offset_x = 300.f;
  s.frames();
  CHECK(st->scroll_offset_x > 0.f);
  s.wrap = true;
  s.frames();
  CHECK_APPROX(st->scroll_offset_x, 0.f);
}

TEST(shrinking_text_clamps_the_offset) {
  Scene s(kLong);
  s.frames();
  s.focus();
  auto *st = s.state();
  CHECK(st != nullptr);
  if (!st)
    return;
  st->cursor_position = kLong.size();
  s.frames();
  CHECK(st->scroll_offset_x > 0.f);
  s.text = "short";
  s.frames();
  CHECK_APPROX(st->scroll_offset_x, 0.f);
  s.wheel(-5.f, 0.f);
  CHECK_APPROX(st->scroll_offset_x, 0.f);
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
  const int result = ui_test::run_registered_tests("text_area h-scroll");
  graphics::shutdown();
  return result;
}

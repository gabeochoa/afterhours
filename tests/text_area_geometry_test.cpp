// A composer states its own geometry, hanabi #658: caller padding honoured
// per side, caret and selection ink from the config or the theme, and a
// published geometry checked against the text the frame actually drew.
#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <cmath>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace ti = afterhours::text_input;

namespace {
FontManager &fonts() {
  if (!EntityHelper::has_singleton<FontManager>()) {
    Entity &e = EntityHelper::createPermanentEntity();
    auto &fm = e.addComponent<FontManager>();
    fm.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fm.load_font(UIComponent::UNSET_FONT, get_default_font());
    EntityHelper::registerSingleton<FontManager>(e);
  }
  return *EntityHelper::get_singleton_cmp<FontManager>();
}
struct Scene {
  ImmTestHarness h;
  Scene() {
    fonts();
    h.context().theme.text_inset = {5.f, 5.f};
    if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>()) {
      cache->set_measure_function(
          [](std::string_view text, std::string_view font_name, float size,
             float spacing) {
            return measure_text(fonts().get_font(std::string(font_name)),
                                std::string(text).c_str(), size, spacing);
          });
      cache->clear();
    }
  }
  Entity *find(const char *name) {
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        return e.get();
    return nullptr;
  }
  void render() {
    h.layout_only();
    capture::clear();
    capture::enable();
    graphics::begin_frame();
    graphics::clear_background(Color{0, 0, 0, 255});
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts(), 0.f);
    graphics::end_frame();
    capture::disable();
  }
};
const capture::DrawnCall *fill_for(EntityID id) {
  for (const auto &c : capture::calls())
    if (c.entity_id == id &&
        (c.op == "rectangle" || c.op == "rectangle_rounded"))
      return &c;
  return nullptr;
}
const capture::DrawnCall *text_call(const std::string &t) {
  for (const auto &c : capture::calls())
    if (c.op == "text" && c.text == t) return &c;
  return nullptr;
}
bool same(const ColorType &a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
struct Area {
  Scene s;
  std::string value;
  ComponentConfig cfg;
  Entity *entity = nullptr;
  Area(std::string v, ComponentConfig c) : value(std::move(v)), cfg(c) {}
  void emit() {
    s.h.begin_frame();
    entity = &text_area(s.h.context(), mk(s.h.root(), 0), value, cfg).ent();
    s.h.layout_only();
  }
  void settle(bool focus = true) {
    emit();
    if (focus)
      if (Entity *f = s.find("text_area_field"))
        s.h.context().set_focus(f->id, FocusSource::Pointer);
    for (int i = 0; i < 3; ++i) emit();
  }
  ti::HasTextAreaState &state() { return entity->get<ti::HasTextAreaState>(); }
};
ComponentConfig base() {
  return ComponentConfig{}
      .with_size({pixels(260), pixels(110)})
      .with_font_size(pixels(20))
      .with_line_height(pixels(24))
      .with_word_wrap(false);
}
} // namespace

TEST(caller_padding_is_honoured_and_published) {
  Area f("hello\nsecond\nthird",
         base().with_padding(Padding{.top = pixels(10),
                                     .left = pixels(18),
                                     .bottom = pixels(10),
                                     .right = pixels(18)}));
  f.settle();
  Entity *field = f.s.find("text_area_field");
  CHECK(field != nullptr);
  if (!field) return;
  CHECK_APPROX(field->get<UIComponent>().computed_padd[Axis::left], 18.f);
  CHECK_APPROX(field->get<UIComponent>().computed_padd[Axis::top], 10.f);
  const auto g = f.state().geometry();
  CHECK(g.laid_out);
  CHECK_APPROX(g.glyph_origin_x, 23.f); // padding + the renderer's inset
  CHECK_APPROX(g.line_height, 24.f);
  CHECK(g.visual_rows == 3);
  CHECK_APPROX(g.content_height, 72.f);
  f.s.render();
  const auto *text = text_call("hello");
  CHECK(text != nullptr);
  if (text) {
    const RectangleType fr = field->get<UIComponent>().rect();
    CHECK_APPROX(text->rect.x, fr.x + g.glyph_origin_x);
    CHECK_APPROX(text->rect.y, fr.y + g.glyph_origin_y);
  }
}

TEST(a_partial_padding_keeps_the_other_defaults) {
  Area f("hello", base().with_padding(Padding{.left = pixels(30)}));
  f.settle();
  Entity *field = f.s.find("text_area_field");
  CHECK(field != nullptr);
  if (!field) return;
  CHECK_APPROX(field->get<UIComponent>().computed_padd[Axis::left], 30.f);
  // h720(4) at 600, not zero and not the caller's left.
  CHECK(std::fabs(field->get<UIComponent>().computed_padd[Axis::top] -
                  4.f * 600.f / 720.f) < 0.6f);
}

TEST(auto_grow_height_is_the_wrap_just_built) {
  Area f("one",
         base()
             .with_auto_grow()
             .with_max_lines(2)
             .with_padding(Padding{.top = pixels(10),
                                   .left = pixels(18),
                                   .bottom = pixels(10),
                                   .right = pixels(18)}));
  f.settle();
  CHECK_APPROX(f.state().geometry().height, 44.f);
  f.value = "one\ntwo\nthree";
  f.emit(); // the box lags a frame; the published height does not
  const auto g = f.state().geometry();
  CHECK(g.visual_rows == 3);
  CHECK(g.capped_rows == 2);
  CHECK_APPROX(g.height, 68.f);
  f.emit();
  Entity *field = f.s.find("text_area_field");
  CHECK(field != nullptr);
  if (field) CHECK_APPROX(field->get<UIComponent>().computed[Axis::Y], 68.f);
}

TEST(caret_and_selection_take_the_callers_ink) {
  const Color caret{255, 128, 0, 255}, band{0, 200, 120, 90};
  Area f("hello world", base().with_caret(caret, 5.f).with_selection_color(band));
  f.settle();
  f.state().selection_anchor = 0;
  f.state().cursor_position = 5;
  f.emit();
  f.s.render();
  Entity *c = f.s.find("text_area_cursor");
  Entity *b = f.s.find("text_area_selection");
  CHECK(c && b);
  if (!c || !b) return;
  const auto *cc = fill_for(c->id);
  const auto *bc = fill_for(b->id);
  CHECK(cc && bc);
  if (!cc || !bc) return;
  CHECK(same(cc->color, caret));
  CHECK_APPROX(cc->rect.width, 5.f);
  CHECK(same(bc->color, band));
}

TEST(the_theme_ink_is_read_when_the_config_says_nothing) {
  Area f("hello world", base());
  f.s.h.context().theme.selection = Color{200, 0, 80, 100};
  f.s.h.context().theme.caret = Color{255, 220, 0, 255};
  f.s.h.context().theme.caret_width = 3.f;
  f.settle();
  f.state().selection_anchor = 0;
  f.state().cursor_position = 5;
  f.emit();
  f.s.render();
  Entity *c = f.s.find("text_area_cursor");
  Entity *b = f.s.find("text_area_selection");
  CHECK(c && b);
  if (!c || !b) return;
  const auto *cc = fill_for(c->id);
  const auto *bc = fill_for(b->id);
  CHECK(cc && bc);
  if (!cc || !bc) return;
  CHECK(same(cc->color, Color{255, 220, 0, 255}));
  CHECK_APPROX(cc->rect.width, 3.f);
  CHECK(same(bc->color, Color{200, 0, 80, 100}));
}

TEST(a_single_line_field_takes_the_same_ink) {
  Scene s;
  std::string value = "hello";
  Entity *entity = nullptr;
  const Color caret{255, 128, 0, 255};
  auto emit = [&] {
    s.h.begin_frame();
    entity = &imm::text_input(s.h.context(), mk(s.h.root(), 0), value,
                              ComponentConfig{}
                                  .with_size({pixels(220), pixels(40)})
                                  .with_font_size(pixels(20))
                                  .with_caret(caret, 4.f)
                                  .with_selection_color(Color{0, 200, 120, 90}))
                  .ent();
    s.h.layout_only();
  };
  emit();
  if (Entity *f = s.find("text_input_field"))
    s.h.context().set_focus(f->id, FocusSource::Pointer);
  for (int i = 0; i < 3; ++i) emit();
  auto &state = entity->get<ti::HasTextInputState>();
  state.selection_anchor = 0;
  state.cursor_position = 3;
  emit();
  s.render();
  Entity *c = s.find("cursor");
  Entity *b = s.find("selection");
  CHECK(c && b);
  if (!c || !b) return;
  const auto *cc = fill_for(c->id);
  const auto *bc = fill_for(b->id);
  CHECK(cc && bc);
  if (!cc || !bc) return;
  CHECK(same(cc->color, caret));
  CHECK_APPROX(cc->rect.width, 4.f);
  CHECK(same(bc->color, Color{0, 200, 120, 90}));
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("text_area_geometry_test");
  graphics::shutdown();
  return result;
}

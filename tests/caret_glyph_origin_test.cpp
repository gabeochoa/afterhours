// One glyph origin per field, hanabi #644, measured the way Hanabi measured
// the bug: capture a frame, read the text call for the line the caret is on
// and the rectangle call for the caret, and compare against that origin
// plus the prefix advance in the face the line drew in. A test that
// re-derived the renderer's arithmetic would agree with the widget exactly
// where the widget was wrong.
//
// 800x600 on purpose: the text area's padding is a share of the window
// (w1280(6) is 3.75px here) and the inset is 5, so they do not cancel
// sideways the way they did in the suite that missed this.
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
  float scale = 1.f;
  Scene() {
    fonts();
    // The harness measures chars * size * 0.5; the renderer draws a real
    // face. A caret test has to have one face, so the cache gets it.
    if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>()) {
      cache->set_measure_function(
          [](std::string_view text, std::string_view font_name, float size,
             float spacing) {
            return measure_text(
                fonts().get_font(std::string(font_name)),
                std::string(text).c_str(), size, spacing);
          });
      cache->clear();
    }
    h.context().theme.text_inset = {5.f, 5.f};
  }
  ~Scene() { imm::ThemeDefaults::get().theme.ui_scale = 1.f; }
  Entity *find(const char *name) {
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        return e.get();
    return nullptr;
  }
  void layout() { h.layout_only(false, {800, 600}, scale); }
  void render(bool batched = false) {
    layout();
    capture::clear();
    capture::enable();
    graphics::begin_frame();
    graphics::clear_background(Color{0, 0, 0, 255});
    if (batched)
      RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), fonts(), 0.f);
    else
      RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
          h.root(), h.context(), fonts(), 0.f);
    graphics::end_frame();
    capture::disable();
  }
};

// The fill a widget painted, rounded or not: which of the two the
// renderer picks for a 2px bar is not the claim.
const capture::DrawnCall *call_for(EntityID id, const char *) {
  for (const auto &c : capture::calls())
    if (c.entity_id == id &&
        (c.op == "rectangle" || c.op == "rectangle_rounded"))
      return &c;
  return nullptr;
}
const capture::DrawnCall *text_call(const std::string &text) {
  for (const auto &c : capture::calls())
    if (c.op == "text" && c.text == text) return &c;
  return nullptr;
}
float advance(const std::string &s, float font_size) {
  return s.empty() ? 0.f
                   : measure_text(fonts().get_font(UIComponent::DEFAULT_FONT),
                                  s.c_str(), font_size, 1.f)
                         .x;
}
void check_near(float got, float want, const char *what) {
  if (std::fabs(got - want) > 0.75f)
    std::fprintf(stderr, "        %s: got %.2f want %.2f (d=%+.2f)\n", what,
                 got, want, got - want);
  ui_test::check(std::fabs(got - want) <= 0.75f, what, __FILE__, __LINE__);
}

struct Input {
  Scene s;
  std::string value;
  Entity *entity = nullptr;
  bool adaptive = false;
  explicit Input(std::string v) : value(std::move(v)) {}
  ComponentConfig config() {
    auto c = ComponentConfig{}
                 .with_size({pixels(220), pixels(40)})
                 .with_font_size(pixels(20));
    if (adaptive) c.with_scaling_mode(ScalingMode::Adaptive);
    return c;
  }
  void emit() {
    s.h.begin_frame();
    entity = &imm::text_input(s.h.context(), mk(s.h.root(), 0), value, config())
                  .ent();
    s.layout();
  }
  void focus_and_settle(int frames = 3) {
    emit();
    if (Entity *f = s.find("text_input_field"))
      s.h.context().set_focus(f->id, FocusSource::Pointer);
    for (int i = 0; i < frames; ++i) emit();
  }
  ti::HasTextInputState &state() {
    return entity->get<ti::HasTextInputState>();
  }
};

struct Area {
  Scene s;
  std::string value;
  Entity *entity = nullptr;
  bool adaptive = false;
  explicit Area(std::string v) : value(std::move(v)) {}
  void emit() {
    s.h.begin_frame();
    auto c = ComponentConfig{}
                 .with_size({pixels(240), pixels(100)})
                 .with_font_size(pixels(20))
                 .with_line_height(pixels(24))
                 .with_word_wrap(false);
    if (adaptive) c.with_scaling_mode(ScalingMode::Adaptive);
    entity = &text_area(s.h.context(), mk(s.h.root(), 0), value, c).ent();
    s.layout();
  }
  void focus_and_settle(int frames = 3) {
    emit();
    if (Entity *f = s.find("text_area_field"))
      s.h.context().set_focus(f->id, FocusSource::Pointer);
    for (int i = 0; i < frames; ++i) emit();
  }
  ti::HasTextAreaState &state() { return entity->get<ti::HasTextAreaState>(); }
};

} // namespace

TEST(a_search_caret_and_band_sit_on_the_glyphs) {
  for (bool batched : {false, true}) {
    Input f("iiiiiiiiiiii");
    f.focus_and_settle();
    f.state().selection_anchor = 2;
    f.state().cursor_position = 5;
    f.emit();
    f.s.render(batched);
    const auto *text = text_call("iiiiiiiiiiii");
    Entity *caret = f.s.find("cursor");
    Entity *band = f.s.find("selection");
    CHECK(text && caret && band);
    if (!text || !caret || !band) continue;
    const auto *caret_call = call_for(caret->id, "rectangle");
    const auto *band_call = call_for(band->id, "rectangle");
    CHECK(caret_call && band_call);
    if (!caret_call || !band_call) continue;
    const float fs = text->rect.height;
    check_near(caret_call->rect.x, text->rect.x + advance("iiiii", fs),
               "input caret x");
    check_near(caret_call->rect.y, text->rect.y, "input caret y");
    check_near(band_call->rect.x, text->rect.x + advance("ii", fs),
               "input band left");
    check_near(band_call->rect.x + band_call->rect.width,
               text->rect.x + advance("iiiii", fs), "input band right");
  }
}

TEST(a_composer_caret_and_band_sit_on_their_line) {
  Area f("first line\niiiiiiiiiiii\nthird");
  f.focus_and_settle();
  f.state().selection_anchor = 11 + 2;
  f.state().cursor_position = 11 + 5;
  f.emit();
  f.s.render();
  const auto *text = text_call("iiiiiiiiiiii");
  Entity *caret = f.s.find("text_area_cursor");
  Entity *band = f.s.find("text_area_selection");
  CHECK(text && caret && band);
  if (!text || !caret || !band) return;
  const auto *caret_call = call_for(caret->id, "rectangle");
  const auto *band_call = call_for(band->id, "rectangle");
  CHECK(caret_call && band_call);
  if (!caret_call || !band_call) return;
  const float fs = text->rect.height;
  check_near(caret_call->rect.x, text->rect.x + advance("iiiii", fs),
             "area caret x");
  // Centred in the same line the glyphs are centred in.
  check_near(caret_call->rect.y + caret_call->rect.height / 2.f,
             text->rect.y + text->rect.height / 2.f, "area caret centre");
  check_near(band_call->rect.x, text->rect.x + advance("ii", fs),
             "area band left");
  check_near(band_call->rect.x + band_call->rect.width,
             text->rect.x + advance("iiiii", fs), "area band right");
}

TEST(clicking_a_glyph_edge_is_that_byte) {
  {
    Input f("iiiiiiiiiiii");
    f.focus_and_settle();
    f.state().clear_selection();
    f.emit();
    f.s.render();
    const auto *text = text_call("iiiiiiiiiiii");
    Entity *field = f.s.find("text_input_field");
    CHECK(text && field);
    if (!text || !field) return;
    f.s.h.context().mouse.pos = {
        text->rect.x + advance("iiiii", text->rect.height), text->rect.y + 4};
    field->get<HasClickListener>().cb(*field);
    CHECK(f.state().cursor_position == 5);
  }
  {
    Area f("first\niiiiiiiiiiii");
    f.focus_and_settle();
    f.state().clear_selection();
    f.emit();
    f.s.render();
    const auto *text = text_call("iiiiiiiiiiii");
    Entity *field = f.s.find("text_area_field");
    CHECK(text && field);
    if (!text || !field) return;
    f.s.h.context().mouse.pos = {
        text->rect.x + advance("iiiii", text->rect.height), text->rect.y + 4};
    field->get<HasClickListener>().cb(*field);
    CHECK(f.state().cursor_position == 6 + 5);
  }
}

TEST(the_scroll_is_decided_before_the_label_is_written) {
  Input f(std::string(80, 'x'));
  f.focus_and_settle();
  f.state().clear_selection();
  f.state().cursor_position = 80;
  f.emit(); // one frame: the text must already have moved with the caret
  f.s.render();
  const auto *text = text_call(std::string(80, 'x'));
  Entity *caret = f.s.find("cursor");
  Entity *field = f.s.find("text_input_field");
  CHECK(text && caret && field);
  if (!text || !caret || !field) return;
  const auto *caret_call = call_for(caret->id, "rectangle");
  CHECK(caret_call != nullptr);
  if (!caret_call) return;
  const RectangleType fr = field->get<UIComponent>().rect();
  check_near(caret_call->rect.x,
             text->rect.x + advance(std::string(80, 'x'), text->rect.height),
             "scrolled caret x");
  CHECK(caret_call->rect.x <= fr.x + fr.width);
  CHECK(f.state().scroll_offset_x > 0.f);

  // A short query replacing a long one comes back to the start.
  f.value = "hi";
  f.emit();
  CHECK(f.state().scroll_offset_x == 0.f);
  f.s.render();
  const auto *short_text = text_call("hi");
  CHECK(short_text != nullptr);
  if (short_text)
    CHECK(short_text->rect.x >= fr.x);
}

TEST(a_scaled_field_keeps_its_caret) {
  Area f("first\niiiiiiiiiiii");
  f.adaptive = true;
  f.s.scale = 2.f;
  f.s.h.context().theme.ui_scale = 2.f;
  imm::ThemeDefaults::get().theme.ui_scale = 2.f;
  f.s.h.context().scaling_mode = ScalingMode::Adaptive;
  f.focus_and_settle();
  f.state().clear_selection();
  f.state().cursor_position = 6 + 5;
  f.emit();
  f.s.render();
  const auto *text = text_call("iiiiiiiiiiii");
  Entity *caret = f.s.find("text_area_cursor");
  CHECK(text && caret);
  if (!text || !caret) return;
  const auto *caret_call = call_for(caret->id, "rectangle");
  CHECK(caret_call != nullptr);
  if (!caret_call) return;
  std::printf("  2x: glyphs %.1f,%.1f caret %.1f,%.1f %.1fx%.1f fs %.1f\n",
              text->rect.x, text->rect.y, caret_call->rect.x,
              caret_call->rect.y, caret_call->rect.width,
              caret_call->rect.height, text->rect.height);
  check_near(caret_call->rect.x,
             text->rect.x + advance("iiiii", text->rect.height), "2x caret x");
  check_near(caret_call->rect.y + caret_call->rect.height / 2.f,
             text->rect.y + text->rect.height / 2.f, "2x caret centre");
  // A line tall, not two.
  CHECK(caret_call->rect.height <= f.state().area_config.line_height);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("caret_glyph_origin_test");
  graphics::shutdown();
  return result;
}

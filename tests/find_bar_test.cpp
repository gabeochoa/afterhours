#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/input_injector.h>
#include <afterhours/src/plugins/e2e_testing/test_input.h>
#include <afterhours/src/plugins/ui/find_bar.h>


using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

FontManager &fonts() {
  if (!EntityHelper::has_singleton<FontManager>()) {
    Entity &entity = EntityHelper::createPermanentEntity();
    auto &manager = entity.addComponent<FontManager>();
    manager.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    manager.load_font(UIComponent::UNSET_FONT, get_default_font());
    EntityHelper::registerSingleton<FontManager>(entity);
  }
  return *EntityHelper::get_singleton_cmp<FontManager>();
}

#if defined(__APPLE__)
constexpr int PRIMARY_KEY = keys::LEFT_SUPER;
#else
constexpr int PRIMARY_KEY = keys::LEFT_CONTROL;
#endif

void press_primary(int key) {
  testing::input_injector::reset_all();
  testing::input_injector::set_key_held(PRIMARY_KEY);
  testing::input_injector::set_key_down(key);
  testing::input_injector::reset_frame();
}

void no_keys() { testing::input_injector::reset_all(); }

Entity *entity_named(ImmTestHarness &h, const char *name) {
  UIComponent *cmp = h.find(name);
  return cmp ? &UICollectionHolder::getEntityForID(cmp->id).asE() : nullptr;
}

void frame(ImmTestHarness &h, FindSession &find) {
  h.begin_frame();
  button(h.context(), mk(h.root(), 0),
         ComponentConfig{}
             .with_label("Document")
             .with_size(ComponentSize{pixels(140.f), pixels(40.f)})
             .with_debug_name("document_button"));
  find.add_text("alpha", "Invoice total, invoice paid");
  find.add_text("beta", "No invoice here");
  find_bar(h.context(), mk(h.root(), 9), find);
  h.layout_only();
}

void open_frame(ImmTestHarness &h, FindSession &find) {
  find.set_query("invoice");
  find.open();
  frame(h, find);
}

} // namespace

TEST(cmd_f_opens_focuses_and_selects_the_query) {
  ImmTestHarness h;
  FindSession find;
  find.set_query("invoice");
  frame(h, find);
  Entity *document = entity_named(h, "document_button");
  CHECK(document != nullptr);
  if (!document)
    return;
  h.context().set_focus(document->id);
  CHECK(!find.is_open());

  press_primary(keys::F);
  frame(h, find);
  no_keys();

  CHECK(find.is_open());
  CHECK(find.matches().size() == 3);
  CHECK(find.current().has_value());
  CHECK(find.current()->entry == "alpha");
  CHECK(find.current()->begin == 0);
  Entity *field = entity_named(h, "find_bar_field");
  CHECK(field != nullptr);
  if (!field)
    return;
  CHECK(h.context().focus_id == field->get<FocusProxy>().target);
  auto &state = field->get<text_input::HasTextInputState>();
  CHECK(state.selected_text() == "invoice");
  Entity *count = entity_named(h, "find_bar_count");
  CHECK(count != nullptr && count->get<HasLabel>().label == "1 / 3");
}

TEST(enter_cycles_both_ways_and_wraps) {
  ImmTestHarness h;
  FindSession find;
  open_frame(h, find);
  CHECK(find.current_index() == std::optional<size_t>(0));

  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  frame(h, find);
  CHECK(find.current_index() == std::optional<size_t>(1));
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  frame(h, find);
  CHECK(find.current_index() == std::optional<size_t>(2));
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  frame(h, find);
  CHECK(find.current_index() == std::optional<size_t>(0));

  testing::input_injector::reset_all();
  testing::input_injector::set_key_held(keys::LEFT_SHIFT);
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  frame(h, find);
  no_keys();
  CHECK(find.current_index() == std::optional<size_t>(2));

  press_primary(keys::G);
  frame(h, find);
  no_keys();
  CHECK(find.current_index() == std::optional<size_t>(0));
}

TEST(typing_a_new_query_lands_on_its_first_match) {
  ImmTestHarness h;
  FindSession find;
  open_frame(h, find);
  testing::test_input::detail::test_mode = true;
  CHECK(testing::test_input::push_text("paid"));
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  frame(h, find);
  testing::test_input::detail::test_mode = false;

  CHECK(find.query() == "paid");
  CHECK(find.matches().size() == 1);
  CHECK(find.current_index() == std::optional<size_t>(0));
  CHECK(find.current()->begin == 23);
}

TEST(a_collapsed_fold_is_found_and_then_left_alone) {
  ImmTestHarness h;
  FindSession find;
  find.set_query("invoice");
  Entity *fold = nullptr;
  auto build = [&] {
    h.begin_frame();
    auto result = searchable_disclosure(
        h.context(), mk(h.root(), 1), find, "notes", "Notes",
        "The hidden invoice is due Friday", [&](Entity &body) {
          div(h.context(), mk(body, 0),
              ComponentConfig{}
                  .with_label("The hidden invoice is due Friday")
                  .with_size(ComponentSize{pixels(420.f), pixels(32.f)})
                  .with_debug_name("notes_body"));
        });
    fold = &result.ent();
    find.add_text("later", "Another invoice");
    find_bar(h.context(), mk(h.root(), 9), find);
    h.layout_only();
  };

  build();
  CHECK(fold != nullptr);
  if (!fold)
    return;
  CHECK(!fold->get<HasDisclosureState>().expanded);
  CHECK(h.find("notes_body") == nullptr);

  find.open();
  build();
  CHECK(fold->get<HasDisclosureState>().expanded);
  build();
  CHECK(h.find("notes_body") != nullptr);

  fold->get<HasDisclosureState>().expanded = false;
  build();
  CHECK(!fold->get<HasDisclosureState>().expanded);

  CHECK(find.next());
  build();
  CHECK(!fold->get<HasDisclosureState>().expanded);
  CHECK(find.previous());
  CHECK(fold->get<HasDisclosureState>().expanded);
}

TEST(an_unbuilt_row_is_revealed_by_its_callback_once) {
  ImmTestHarness h;
  FindSession find;
  int stale = 0;
  int scrolled_to = -1;
  auto build = [&] {
    h.begin_frame();
    find.add_text("row:42", "old text", [&] { stale++; });
    find.add_text("row:42", "invoice forty two",
                  [&] { scrolled_to = 42; });
    find_bar(h.context(), mk(h.root(), 9), find);
    h.layout_only();
  };
  find.set_query("invoice");
  find.open();
  build();
  CHECK(find.matches().size() == 1);
  CHECK(stale == 0);
  CHECK(scrolled_to == 42);

  scrolled_to = -1;
  build();
  CHECK(scrolled_to == -1);
}

TEST(a_built_element_is_scrolled_into_view) {
  ImmTestHarness h;
  FindSession find;
  Entity *view = nullptr;
  auto build = [&] {
    h.begin_frame();
    auto scroll = div(
        h.context(), mk(h.root(), 1),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(240.f), pixels(100.f)})
            .with_overflow(Overflow::Scroll, Axis::Y)
            .with_flex_direction(FlexDirection::Column)
            .with_debug_name("find_scroll"));
    view = &scroll.ent();
    for (int i = 0; i < 20; ++i) {
      auto row = div(h.context(), mk(scroll.ent(), i),
                     ComponentConfig{}
                         .with_label("Row " + std::to_string(i))
                         .with_size(ComponentSize{percent(1.f), pixels(20.f)})
                         .with_debug_name("find_row"));
      if (i == 10)
        find.add_element("row:10", "the invoice row", row.ent());
    }
    find_bar(h.context(), mk(h.root(), 9), find);
    h.layout_only();
    MeasureScrollViews measure;
    measure.for_each_with(*view, view->get<HasScrollView>(),
                          view->get<UIComponent>(), 0.f);
  };

  build();
  CHECK(view != nullptr);
  if (!view)
    return;
  CHECK_APPROX(view->get<HasScrollView>().scroll_offset.y, 0.f);
  find.set_query("invoice");
  find.open();
  build();
  CHECK_APPROX(view->get<HasScrollView>().scroll_offset.y, 120.f);
}

TEST(case_empty_and_missing_queries_say_so) {
  ImmTestHarness h;
  FindSession find;
  find.set_query("INVOICE");
  find.open();
  frame(h, find);
  CHECK(find.matches().size() == 3);

  find.set_case_sensitive(true);
  frame(h, find);
  CHECK(find.matches().empty());
  Entity *count = entity_named(h, "find_bar_count");
  CHECK(count != nullptr && count->get<HasLabel>().label == "0 / 0");

  find.set_query("");
  frame(h, find);
  CHECK(find.matches().empty());
  CHECK(!find.current().has_value());
  CHECK(!find.next());
}

TEST(escape_closes_and_gives_focus_back) {
  ImmTestHarness h;
  FindSession find;
  frame(h, find);
  Entity *document = entity_named(h, "document_button");
  CHECK(document != nullptr);
  if (!document)
    return;
  h.context().set_focus(document->id);
  open_frame(h, find);
  CHECK(h.context().focus_id != document->id);

  h.context().last_action = ui_test::TestInputAction::MenuBack;
  frame(h, find);
  CHECK(!find.is_open());
  CHECK(h.context().focus_id == document->id);
  const auto spans = find.spans_for("alpha", "Invoice total",
                                    Color{1, 2, 3, 255}, Color{4, 5, 6, 255},
                                    Color{7, 8, 9, 255});
  CHECK(spans.size() == 1);
  CHECK(spans.front().text == "Invoice total");
}

TEST(spans_paint_the_current_match_apart_from_the_rest) {
  ImmTestHarness h;
  FindSession find;
  open_frame(h, find);
  const Color plain{220, 226, 238, 255};
  const Color matched{110, 170, 255, 255};
  const Color current{255, 196, 80, 255};
  const auto spans = find.spans_for("alpha", "Invoice total, invoice paid",
                                    plain, matched, current);
  CHECK(spans.size() == 4);
  if (spans.size() != 4)
    return;
  CHECK(spans[0].text == "Invoice");
  CHECK(spans[0].color.r == current.r);
  CHECK(spans[0].weight == colors::FontWeight::Bold);
  CHECK(spans[1].text == " total, ");
  CHECK(spans[2].text == "invoice");
  CHECK(spans[2].color.r == matched.r);
  CHECK(spans[3].text == " paid");
}

TEST(the_buttons_step_and_close) {
  ImmTestHarness h;
  FindSession find;
  open_frame(h, find);
  Entity *next = entity_named(h, "find_bar_next");
  CHECK(next != nullptr);
  if (!next)
    return;
  next->get<HasClickListener>().down = true;
  frame(h, find);
  next->get<HasClickListener>().down = false;
  CHECK(find.current_index() == std::optional<size_t>(1));

  Entity *close = entity_named(h, "find_bar_close");
  CHECK(close != nullptr);
  if (!close)
    return;
  close->get<HasClickListener>().down = true;
  frame(h, find);
  close->get<HasClickListener>().down = false;
  CHECK(!find.is_open());
}

TEST(render_find_over_a_document) {
  ImmTestHarness h;
  FindSession find;
  const std::string text = "invoice and invoice";
  auto build = [&] {
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_styled_label(find.spans_for(
                "doc", text, Color{220, 220, 220, 255},
                Color{116, 176, 255, 255}, Color{255, 198, 82, 255}))
            .with_size(ComponentSize{pixels(500.f), pixels(50.f)})
            .with_transparent_bg()
            .with_font_size(pixels(28.f)));
    find.add_text("doc", text);
    find_bar(h.context(), mk(h.root(), 9), find);
    h.layout_only();
  };
  build();
  find.set_query("invoice");
  find.open();
  build();
  build();
  CHECK(find.matches().size() == 2);
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts(), 0.f);
  graphics::end_frame();
  auto cap = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value());
  int current = 0, matched = 0;
  for (size_t o = 0; o + 2 < cap->pixels.size(); o += 4) {
    const int r = cap->pixels[o], g = cap->pixels[o + 1], b = cap->pixels[o + 2];
    if (r > 200 && g > 140 && g < 225 && b < 130) ++current;
    if (b > 200 && r < 170 && g > 120) ++matched;
  }
  CHECK(current > 20);
  CHECK(matched > 20);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  (void)fonts();
  const int result = ui_test::run_registered_tests("find bar");
  graphics::shutdown();
  return result;
}

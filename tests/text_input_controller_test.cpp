#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/test_input.h>
#include <afterhours/src/plugins/ui/text_input/component.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

FontManager &test_fonts() {
  if (!EntityHelper::has_singleton<FontManager>()) {
    Entity &entity = EntityHelper::createPermanentEntity();
    auto &manager = entity.addComponent<FontManager>();
    manager.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    manager.load_font(UIComponent::UNSET_FONT, get_default_font());
    EntityHelper::registerSingleton<FontManager>(entity);
  }
  return *EntityHelper::get_singleton_cmp<FontManager>();
}

struct QueuedKeys {
  QueuedKeys() { testing::test_input::detail::test_mode = true; }
  ~QueuedKeys() { testing::test_input::detail::test_mode = false; }
};

ComponentConfig field_config() {
  return ComponentConfig{}.with_size(
      ComponentSize{pixels(320.f), pixels(44.f)});
}

ElementResult emit(ImmTestHarness &h, std::string &text,
                   TextInputController &controller,
                   ComponentConfig config = field_config(), int index = 0) {
  h.begin_frame();
  ElementResult result =
      imm::text_input(h.context(), mk(h.root(), index), text, controller,
                      config);
  h.layout_only();
  return result;
}

text_input::HasTextInputState &state_of(ElementResult &result) {
  return result.ent().get<text_input::HasTextInputState>();
}

EntityID field_id(ElementResult &result) {
  return result.ent().get<FocusProxy>().target;
}

} // namespace

TEST(a_new_field_takes_focus_selection_and_the_queued_key) {
  ImmTestHarness h;
  std::string query;
  TextInputController find;
  // Cmd+F, handled before the field has ever built, with the first
  // keystroke already in the queue behind it.
  find.set_text("last query").request_focus().select_all();
  CHECK(find.has_pending_requests());

  QueuedKeys keys;
  testing::test_input::push_char('x');
  auto result = emit(h, query, find);

  // Typing replaced the selected text in that first build, which is the
  // whole point: focusing the returned entity would have missed the key.
  CHECK(query == "x");
  CHECK(static_cast<bool>(result));
  CHECK(state_of(result).is_focused);
  CHECK(h.context().focus_id == field_id(result));
  CHECK(!find.has_pending_requests());
}

TEST(requests_wait_for_the_field_and_then_run_once) {
  ImmTestHarness h;
  std::string text = "draft";
  TextInputController controller;
  controller.request_focus().set_caret(2);

  for (int frame = 0; frame < 3; ++frame) {
    h.begin_frame();
    h.layout_only();
  }
  CHECK(controller.has_pending_requests());

  auto result = emit(h, text, controller);
  CHECK(state_of(result).is_focused);
  CHECK(state_of(result).cursor_position == 2);

  h.context().set_focus(h.context().FAKE);
  (void)emit(h, text, controller);
  CHECK(!state_of(result).is_focused);
  CHECK(h.context().focus_id == h.context().FAKE);
}

TEST(set_text_is_a_host_replacement_and_selection_reads_the_new_text) {
  ImmTestHarness h;
  std::string text = "a much longer old draft";
  TextInputController controller;
  auto result = emit(h, text, controller);
  auto &state = state_of(result);
  state.selection_anchor = 0;
  state.cursor_position = 4;
  state.scroll_offset_x = 80.f;
  state.push_undo_snapshot();

  controller.set_text("caf\xFF").select(1, 3);
  auto again = emit(h, text, controller);

  // Invalid UTF-8 is sanitized on the way in and the bound string is told,
  // the widget does not report a user edit, and nothing indexes the old
  // text any more.
  CHECK(text == std::string("caf\xEF\xBF\xBD"));
  CHECK(!static_cast<bool>(again));
  CHECK(state.scroll_offset_x == 0.f);
  CHECK(state.selected_text() == "af");
  CHECK(!state.undo());
  CHECK(text == std::string("caf\xEF\xBF\xBD"));
}

TEST(a_range_keeps_its_direction_and_snaps_to_graphemes) {
  ImmTestHarness h;
  // a, then e + combining acute (bytes 1..4), then z.
  std::string text = "ae\xCC\x81z";
  TextInputController controller;
  controller.select(99, 2);
  auto result = emit(h, text, controller);
  auto &state = state_of(result);

  CHECK(state.selection_anchor.has_value());
  CHECK(*state.selection_anchor == text.size());
  // 2 is inside the combining sequence; the caret end snaps to its start,
  // and it is still the caret end rather than the smaller number.
  CHECK(state.cursor_position == 1);
  CHECK(state.selected_text() == std::string("e\xCC\x81z"));

  controller.set_caret(4);
  (void)emit(h, text, controller);
  CHECK(!state.has_selection());
  CHECK(state.cursor_position == 4);
}

TEST(selecting_does_not_steal_focus_and_focus_keeps_the_caret) {
  ImmTestHarness h;
  std::string text = "filter";
  TextInputController controller;
  controller.set_caret(2);
  auto result = emit(h, text, controller);
  CHECK(!state_of(result).is_focused);
  CHECK(state_of(result).cursor_position == 2);

  controller.request_focus();
  (void)emit(h, text, controller);
  // Tab selects everything; a caller asking only for focus did not.
  CHECK(state_of(result).is_focused);
  CHECK(!state_of(result).has_selection());
  CHECK(state_of(result).cursor_position == 2);
}

TEST(a_disabled_field_drops_focus_but_not_the_hosts_text) {
  ImmTestHarness h;
  std::string text = "old";
  TextInputController controller;
  controller.set_text("seeded").request_focus().select_all();
  auto result = emit(h, text, controller,
                     field_config().with_disabled(true));
  CHECK(text == "seeded");
  CHECK(state_of(result).selected_text() == "seeded");
  CHECK(!state_of(result).is_focused);

  (void)emit(h, text, controller);
  CHECK(!state_of(result).is_focused);
}

TEST(a_readonly_field_can_be_focused_and_selected_but_not_typed_into) {
  ImmTestHarness h;
  std::string text = "receipt 1042";
  TextInputController controller;
  controller.request_focus().select(8, 12);
  QueuedKeys keys;
  testing::test_input::push_char('x');
  auto result =
      emit(h, text, controller, field_config().with_readonly());
  CHECK(text == "receipt 1042");
  CHECK(state_of(result).is_focused);
  CHECK(state_of(result).selected_text() == "1042");
}

TEST(the_last_request_of_a_kind_wins_and_clearing_drops_the_batch) {
  ImmTestHarness h;
  std::string text = "kept";
  TextInputController controller;
  controller.set_text("first").set_text("second").select_all().set_caret(1);
  auto result = emit(h, text, controller);
  CHECK(text == "second");
  CHECK(!state_of(result).has_selection());
  CHECK(state_of(result).cursor_position == 1);

  controller.set_text("never").request_focus().select_all();
  controller.clear_requests();
  CHECK(!controller.has_pending_requests());
  (void)emit(h, text, controller);
  CHECK(text == "second");
  CHECK(!state_of(result).is_focused);
}

TEST(render_a_field_the_controller_opened) {
  ImmTestHarness h;
  std::string query;
  std::string note = "Quarterly report";
  TextInputController find;
  TextInputController idle;

  auto build = [&] {
    h.begin_frame();
    auto screen = div(
        h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
            .with_custom_background(Color{15, 18, 25, 255})
            .with_flex_direction(FlexDirection::Column)
            .with_padding(Padding::all(pixels(48.f)))
            .with_gap(pixels(22.f))
            .with_debug_name("shot_root"));
    div(h.context(), mk(screen.ent(), 90),
        ComponentConfig{}
            .with_label("A find field, opened by its controller")
            .with_size(ComponentSize{pixels(560.f), pixels(34.f)})
            .with_custom_text_color(Color{238, 242, 250, 255})
            .with_font_size(pixels(25.f)));
    div(h.context(), mk(screen.ent(), 91),
        ComponentConfig{}
            .with_label("Focused, with only the last word selected")
            .with_size(ComponentSize{pixels(460.f), pixels(24.f)})
            .with_custom_text_color(Color{150, 162, 182, 255})
            .with_font_size(pixels(17.f)));
    imm::text_input(
        h.context(), mk(screen.ent(), 1), query, find,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(520.f), pixels(52.f)})
            .with_custom_background(Color{29, 35, 49, 255})
            .with_custom_text_color(Color{240, 244, 252, 255})
            .with_font_size(pixels(21.f))
            .with_corner_radius(10.f)
            .with_placeholder("Find"));
    div(h.context(), mk(screen.ent(), 92),
        ComponentConfig{}
            .with_label("The field nobody asked anything of")
            .with_size(ComponentSize{pixels(460.f), pixels(24.f)})
            .with_custom_text_color(Color{150, 162, 182, 255})
            .with_font_size(pixels(17.f)));
    imm::text_input(
        h.context(), mk(screen.ent(), 2), note, idle,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(520.f), pixels(52.f)})
            .with_custom_background(Color{29, 35, 49, 255})
            .with_custom_text_color(Color{240, 244, 252, 255})
            .with_font_size(pixels(21.f))
            .with_corner_radius(10.f));
    h.layout_only();
  };

  // One layout pass first, as every new field needs before its padding and
  // caret geometry converge; the requests are made between frames.
  build();
  find.set_text("invoice total").request_focus().select(8, 13);
  build();
  CHECK(query == "invoice total");
  CHECK(h.find("selection") != nullptr);
  CHECK(h.find("selection")->rect().width > 20.f);

  graphics::begin_frame();
  graphics::clear_background(Color{15, 18, 25, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), test_fonts(), 0.f);
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::filesystem::create_directories("/tmp/ah-wm-ui-shots");
  const std::filesystem::path out =
      "/tmp/ah-wm-ui-shots/wm-text-input-doors.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  (void)test_fonts();
  const int result = ui_test::run_registered_tests("text input controller");
  graphics::shutdown();
  return result;
}

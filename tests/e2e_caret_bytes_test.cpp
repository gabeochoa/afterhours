// The caret by byte, against real fields rendered for real.
//
// Raylib headless rather than the recording backend, because the
// whole question is where a face put a glyph edge and the recording
// backend's measure is arithmetic. The loop is an app's: reset the
// injected frame, dispatch, handle commands, update the pointer,
// build, lay out, resolve the hit, click and drag, render. A byte
// verb that only worked when a test called the listener by hand
// would not be a verb.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/runner.h>
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <chrono>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;
using ui_test::ImmTestHarness;

namespace {

struct Scene {
  ImmTestHarness h;
  std::string draft;
  std::string search;
  bool masked = false;
  bool duplicate = false;
  std::string other = "another composer";

  explicit Scene(
      std::string draft_text = "illuminated letters\nsecond line here",
      std::string search_text = "illuminated search", bool mask = false)
      : draft(std::move(draft_text)),
        search(std::move(search_text)),
        masked(mask) {
    test_input::detail::test_mode = true;
    test_input::reset_all();
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<ui::UIContext<ui_test::TestInputAction>>());
    EntityHelper::registerSingleton<ui::UIContext<ui_test::TestInputAction>>(
        h.context_entity());
    if (!EntityHelper::has_singleton<ui::FontManager>()) {
      Entity &entity = EntityHelper::createPermanentEntity();
      auto &fonts = entity.addComponent<ui::FontManager>();
      fonts.load_font(ui::UIComponent::DEFAULT_FONT, get_default_font());
      fonts.load_font(ui::UIComponent::UNSET_FONT, get_default_font());
      EntityHelper::registerSingleton<ui::FontManager>(entity);
    }
  }
  ~Scene() {
    test_input::reset_all();
    test_input::detail::test_mode = false;
    capture::disable();
  }

  void frame() {
    h.context().mouse.update(1.f / 60.f, h.context().hot_id);
    h.context().set_hot(h.context().ROOT);
    h.begin_frame();
    ui::imm::text_area(
        h.context(), ui::imm::mk(h.root(), 0), draft,
        ui::imm::ComponentConfig{}
            .with_size({ui::pixels(400), ui::pixels(160)})
            .with_absolute_position(50, 50)
            .with_font(ui::UIComponent::DEFAULT_FONT, 20.f)
            .with_line_height(ui::pixels(24.f))
            .with_debug_name("composer"));
    if (duplicate) {
      auto panel = ui::imm::div(h.context(), ui::imm::mk(h.root(), 7),
                                ui::imm::ComponentConfig{}
                                    .with_size({ui::pixels(260), ui::pixels(160)})
                                    .with_absolute_position(500, 50)
                                    .with_debug_name("panel"));
      ui::imm::text_area(
          h.context(), ui::imm::mk(panel.ent(), 0), other,
          ui::imm::ComponentConfig{}
              .with_size({ui::pixels(240), ui::pixels(120)})
              .with_absolute_position(0, 0)
              .with_font(ui::UIComponent::DEFAULT_FONT, 20.f)
              .with_line_height(ui::pixels(24.f))
              .with_debug_name("composer"));
    }
    auto search_config = ui::imm::ComponentConfig{}
                             .with_size({ui::pixels(400), ui::pixels(44)})
                             .with_absolute_position(50, 300)
                             .with_font(ui::UIComponent::DEFAULT_FONT, 20.f)
                             .with_placeholder("Search the archive")
                             .with_debug_name("search");
    if (masked) search_config.with_mask_char('*');
    ui::imm::text_input(h.context(), ui::imm::mk(h.root(), 1), search,
                        search_config);
    h.layout_only();

    ui::ResolveHitTarget<ui_test::TestInputAction> hit;
    hit.context = &h.context();
    hit.resolve();
    ui::HandleClicks<ui_test::TestInputAction> clicks;
    clicks.context = &h.context();
    ui::HandleDrags<ui_test::TestInputAction> drags;
    drags.context = &h.context();
    for (const auto &e : h.coll.get_entities()) {
      if (!e || !e->has<ui::UIComponent>()) continue;
      if (e->has<ui::HasClickListener>())
        clicks.for_each_with(*e, e->get<ui::UIComponent>(),
                             e->get<ui::HasClickListener>(), 0.f);
      if (e->has<ui::HasDragListener>())
        drags.for_each_with(*e, e->get<ui::UIComponent>(),
                            e->get<ui::HasDragListener>(), 0.f);
    }
    if (!h.context().mouse.left_down)
      h.context().set_active(h.context().ROOT);
    ui::imm::retire_unbuilt_ui_elements();

    VisibleTextRegistry::instance().clear();
    graphics::begin_frame();
    graphics::clear_background(Color{0, 0, 0, 255});
    ui::RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(),
        *EntityHelper::get_singleton_cmp<ui::FontManager>(), 0.f);
    graphics::end_frame();
  }

  bool run(std::string_view script) {
    static int serial = 0;
    const auto path =
        std::filesystem::temp_directory_path() /
        ("afterhours-caret-bytes-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()) +
         "-" + std::to_string(serial++) + ".e2e");
    std::ofstream(path) << script;
    reset_command_error_count();
    auto &coll = EntityHelper::get_default_collection();
    coll.merge_entity_arrays();
    for (auto &e : coll.get_entities())
      if (e && e->has<PendingE2ECommand>()) e->cleanup = true;
    coll.cleanup();
    SystemManager sm;
    register_builtin_handlers(sm);
    ui_commands::register_ui_commands<ui_test::TestInputAction>(sm);
    register_unknown_handler(sm);
    register_cleanup(sm);
    E2ERunner runner;
    runner.set_timeout(60.f);
    runner.load_script(path.string());
    frame();
    frame();
    for (int i = 0; i < 600 && !runner.is_finished(); ++i) {
      test_input::reset_frame();
      runner.tick(1.f / 60.f);
      coll.merge_entity_arrays();
      sm.tick(EntityHelper::get_entities_for_mod(), 1.f / 60.f);
      coll.cleanup();
      frame();
    }
    const bool passed = runner.is_finished() && !runner.has_failed();
    std::filesystem::remove(path);
    reset_command_error_count();
    return passed;
  }
};

} // namespace

TEST(a_click_on_a_narrow_glyph_edge_lands_on_that_byte) {
  Scene scene;
  // Focused first, because a first click on an unfocused text_input
  // selects the lot -- the widget's own choice, not the verb's.
  CHECK(scene.run(R"e2e(
focus_ui search
wait_frames 3
click_text_byte search 5
expect_input_caret search 5 anchor=none
expect_caret_aligned search
)e2e"));
}

TEST(a_double_click_selects_the_word_and_the_band_sits_on_it) {
  Scene scene;
  CHECK(scene.run(R"e2e(
focus_ui search
wait_frames 3
double_click_text_byte search 2
expect_selected_text search "illuminated"
expect_input_caret search 11 anchor 0
expect_caret_aligned search with_selection
)e2e"));
}

TEST(the_composer_takes_clicks_by_byte_on_either_line) {
  {
    Scene scene;
    CHECK(scene.run(R"e2e(
click_text_byte composer 5
expect_input_caret composer 5 anchor=none
)e2e"));
  }
  {
    Scene scene;
    // Byte 23 is three bytes into the second visual row.
    CHECK(scene.run("click_text_byte composer 23\n"
                    "expect_input_caret composer 23 anchor=none\n"));
  }
  {
    Scene scene;
    CHECK(scene.run(R"e2e(
double_click_text_byte composer 2
expect_selected_text composer "illuminated"
expect_input_caret composer 11 anchor 0
)e2e"));
  }
}

TEST(a_drag_knows_which_end_the_caret_is_on) {
  {
    Scene scene;
    CHECK(scene.run(R"e2e(
drag_text_bytes composer 5 11
expect_input_caret composer 11 anchor 5
expect_input_selection composer 5 11
)e2e"));
  }
  {
    // The same normalised range, the other caret. This is the
    // assertion expect_input_selection cannot make.
    Scene scene;
    CHECK(scene.run(R"e2e(
drag_text_bytes composer 11 5
expect_input_caret composer 5 anchor 11
expect_input_selection composer 5 11
)e2e"));
    CHECK(!scene.run("expect_input_caret composer 11 anchor 5\n"));
  }
}

TEST(bytes_are_bytes_and_a_hint_sits_where_the_caret_does) {
  {
    // café is five bytes; byte 5 is the space after it, byte 4 is
    // inside the accent.
    Scene scene("café illuminated", "");
    CHECK(scene.run("click_text_byte composer 5\n"
                    "expect_input_caret composer 5\n"));
    CHECK(!scene.run("click_text_byte composer 4\n"));
    CHECK(!scene.run("click_text_byte composer 999\n"));
  }
  {
    Scene scene("", "");
    CHECK(scene.run(R"e2e(
focus_ui search
wait_frames 3
expect_input_caret search 0 anchor=none
expect_caret_aligned search
)e2e"));
  }
}

TEST(spellings_that_cannot_mean_anything_fail_as_themselves) {
  {
  Scene scene;
  CHECK(!scene.run("expect_input_caret composer five\n"));
  CHECK(!scene.run("expect_input_caret composer 5 sideways\n"));
  CHECK(!scene.run("expect_input_caret no_such_field 0\n"));
  CHECK(!scene.run("expect_caret_aligned composer with_fries\n"));
  CHECK(!scene.run("drag_text_bytes composer 5\n"));
  }
  Scene masked("draft", "secret", true);
  // The caret is still a byte; the glyphs are not.
  CHECK(masked.run("expect_input_caret search 6\n"));
  CHECK(!masked.run("click_text_byte search 2\n"));
  CHECK(!masked.run("expect_caret_aligned search\n"));
}

TEST(two_composers_need_a_scope) {
  Scene scene;
  scene.duplicate = true;
  CHECK(!scene.run("click_text_byte composer 3\n"));
  CHECK(scene.run("click_text_byte composer 3 under=panel\n"
                  "expect_input_caret composer 3 under=panel\n"));
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("E2E caret bytes");
  graphics::shutdown();
  return result;
}

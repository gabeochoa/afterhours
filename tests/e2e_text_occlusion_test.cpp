// Visible text knows what was painted over it.
//
// The scene is rendered for real, by both renderers, and asserted on
// with real scripts: a registry-only test would pass a version no
// renderer ever fed, which is most of this change. The geometry the
// renderers cannot easily stage -- two occluders that only cover a
// label between them, a rounded corner -- is read off the registry
// directly.
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <chrono>
#include <fstream>

using namespace afterhours;
using namespace afterhours::testing;
using ui_test::ImmTestHarness;

namespace {

struct Scene {
  ImmTestHarness h;
  std::string cover;
  bool batched = false;

  explicit Scene(std::string style, bool use_batched = false)
      : cover(std::move(style)), batched(use_batched) {
    test_input::detail::test_mode = true;
  }
  ~Scene() {
    test_input::detail::test_mode = false;
    VisibleTextRegistry::instance().clear();
  }

  void frame() {
    h.begin_frame();
    const auto label = [this](int slot, const char *text, float x, float y) {
      ui::imm::div(h.context(), ui::imm::mk(h.root(), slot),
                   ui::imm::ComponentConfig{}
                       .with_size({ui::pixels(200), ui::pixels(40)})
                       .with_absolute_position(x, y)
                       .with_transparent_bg()
                       .with_label(text));
    };
    // Built first and lifted by layer, so paint order and document
    // order disagree and only one of them can be right.
    if (cover == "layer")
      ui::imm::div(h.context(), ui::imm::mk(h.root(), 9),
                   ui::imm::ComponentConfig{}
                       .with_size({ui::pixels(240), ui::pixels(80)})
                       .with_absolute_position(80, 80)
                       .with_custom_background(Color{20, 20, 30, 255})
                       .with_render_layer(10)
                       .with_label("popover words"));
    label(0, "under the popover", 100, 100);
    label(1, "beside it", 100, 200);

    auto config = ui::imm::ComponentConfig{}
                      .with_size({ui::pixels(240), ui::pixels(80)})
                      .with_absolute_position(80, 80)
                      .with_label("popover words");
    if (cover == "opaque" || cover == "modal")
      config.with_custom_background(Color{20, 20, 30, 255});
    if (cover == "modal")
      config.with_size({ui::pixels(800), ui::pixels(600)})
          .with_absolute_position(0, 0)
          .with_label("");
    if (cover == "partial")
      config.with_size({ui::pixels(100), ui::pixels(40)})
          .with_absolute_position(100, 100)
          .with_custom_background(Color{20, 20, 30, 255})
          .with_label("");
    if (cover == "scrim")
      config.with_custom_background(Color{20, 20, 30, 120});
    if (cover == "faded")
      config.with_custom_background(Color{20, 20, 30, 255}).with_opacity(0.5f);
    if (cover == "gradient")
      config.with_gradient(Color{20, 20, 30, 255}, Color{60, 60, 80, 255});
    if (cover == "gradient_fade")
      config.with_gradient(Color{20, 20, 30, 255}, Color{60, 60, 80, 0});
    if (cover == "rounded")
      config.with_custom_background(Color{20, 20, 30, 255})
          .with_corner_radius(16.f);
    if (cover != "layer" && cover != "none")
      ui::imm::div(h.context(), ui::imm::mk(h.root(), 2), config);

    VisibleTextRegistry::instance().clear();
    if (batched)
      h.render_batched();
    else
      h.render();
  }

  bool run(std::string_view script) {
    static int serial = 0;
    const auto path =
        std::filesystem::temp_directory_path() /
        ("afterhours-text-occlusion-" +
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
    register_unknown_handler(sm);
    register_cleanup(sm);
    E2ERunner runner;
    runner.set_timeout(60.f);
    runner.load_script(path.string());
    frame();
    for (int i = 0; i < 300 && !runner.is_finished(); ++i) {
      runner.tick(1.f / 60.f);
      coll.merge_entity_arrays();
      sm.tick(EntityHelper::get_entities_for_mod(), 1.f / 60.f);
      coll.cleanup();
      frame(); // the render the checkpoint is waiting for
    }
    const bool passed = runner.is_finished() && !runner.has_failed();
    std::filesystem::remove(path);
    reset_command_error_count();
    return passed;
  }
};

} // namespace

TEST(an_opaque_popover_takes_the_words_under_it) {
  for (bool batched : {false, true}) {
    {
      Scene scene("opaque", batched);
      CHECK(scene.run(R"e2e(
expect_text "popover words"
expect_text "beside it"
expect_text_fully_visible "beside it"
expect_no_text "under the popover"
)e2e"));
      auto &registry = VisibleTextRegistry::instance();
      CHECK(registry.painted_count() == 3);
      CHECK(registry.get_texts().size() == 2);
      CHECK(!registry.contains("UNDER THE POPOVER"));
      CHECK(!registry.contains_ignoring_case("UNDER THE POPOVER"));
      CHECK(!registry.has_exact("under the popover"));
      // Who covered it, and on what layer, is in the registry rather
      // than in a screenshot somebody has to open.
      bool named = false;
      for (const auto &entry : registry.entries())
        if (entry.text == "under the popover") {
          named = entry.entity_id >= 0;
          CHECK(registry.coverage(entry) == TextCoverage::Occluded);
        }
      CHECK(named);
      CHECK(!registry.occluders().empty());
      CHECK(registry.occluders().back().entity_id >= 0);
    }
    {
      Scene scene("none", batched);
      CHECK(scene.run("expect_text_fully_visible \"under the popover\"\n"));
    }
    {
      // Earlier in the document, above it by layer.
      Scene scene("layer", batched);
      CHECK(scene.run("expect_no_text \"under the popover\"\n"
                      "expect_text \"popover words\"\n"));
      bool lifted = false;
      for (const auto &occluder : VisibleTextRegistry::instance().occluders())
        lifted = lifted || occluder.layer == 10;
      CHECK(lifted);
    }
  }
}

TEST(partial_coverage_is_its_own_answer) {
  for (bool batched : {false, true}) {
    Scene scene("partial", batched);
    CHECK(scene.run("expect_text \"under the popover\"\n"));
    CHECK(!scene.run("expect_text_fully_visible \"under the popover\"\n"));
    auto &registry = VisibleTextRegistry::instance();
    for (const auto &entry : registry.entries())
      if (entry.text == "under the popover")
        CHECK(registry.coverage(entry) == TextCoverage::PartiallyOccluded);
  }
}

TEST(a_scrim_dims_words_without_taking_them) {
  for (const char *style : {"scrim", "faded", "gradient_fade"}) {
    Scene scene(style);
    CHECK(scene.run("expect_text_fully_visible \"under the popover\"\n"));
  }
  {
    Scene scene("gradient");
    CHECK(scene.run("expect_no_text \"under the popover\"\n"));
  }
  {
    Scene scene("rounded");
    CHECK(scene.run("expect_no_text \"under the popover\"\n"));
  }
}

TEST(a_modal_over_everything_still_answers_expect_no_text) {
  Scene scene("modal");
  // The popover has no words of its own, so nothing is readable.
  // expect_no_text used to wait for readable text to prove a render
  // had arrived, which is waiting out its budget on its own case.
  CHECK(scene.run("expect_no_text \"under the popover\"\n"));
  CHECK(VisibleTextRegistry::instance().painted_count() == 2);
}

TEST(occluders_combine_and_corners_do_not_overreach) {
  auto &registry = VisibleTextRegistry::instance();
  registry.clear();
  registry.register_occluder(0, 0, 400, 400); // painted first: a backdrop
  registry.register_text_in_clip("between them", 100, 100, 200, 40, 0, 0, 800,
                                 600, 3, 42);
  CHECK(registry.contains_fully_visible("between them"));
  registry.register_occluder(100, 100, 100, 40, 4, 43);
  CHECK(registry.contains("between them"));
  CHECK(!registry.contains_fully_visible("between them"));
  registry.register_occluder(200, 100, 100, 40, 4, 44);
  CHECK(!registry.contains("between them"));
  const auto entry = registry.entries().front();
  CHECK(entry.layer == 3 && entry.entity_id == 42);
  CHECK(registry.coverage(entry) == TextCoverage::Occluded);

  // A rounded fill covers its middle and not the square its corners
  // were cut from.
  registry.clear();
  registry.register_text_in_clip("in the corner", 0, 0, 20, 20, 0, 0, 800, 600);
  registry.register_text_in_clip("in the middle", 40, 40, 20, 20, 0, 0, 800,
                                 600);
  registry.register_rounded_occluder(0, 0, 100, 100, 50.f);
  CHECK(registry.contains("in the corner"));
  CHECK(!registry.contains("in the middle"));

  // Half a filename under a popover is not the filename.
  registry.clear();
  registry.register_text_in_clip("report", 100, 50, 60, 20, 0, 0, 800, 600);
  registry.register_text_in_clip(".pdf", 168, 50, 30, 20, 0, 0, 800, 600);
  CHECK(registry.contains("report .pdf"));
  registry.register_occluder(168, 50, 30, 20);
  CHECK(!registry.contains("report .pdf"));
  CHECK(registry.contains("report"));

  // An occluder over the part a clip already took takes nothing.
  registry.clear();
  registry.register_text_in_clip("clipped", 0, 0, 200, 40, 100, 0, 100, 40);
  registry.register_occluder(0, 0, 100, 40);
  CHECK(registry.contains("clipped"));
  CHECK(registry.coverage(registry.entries().front()) ==
        TextCoverage::Visible);
  CHECK(!registry.contains_fully_visible("clipped")); // the clip, still

  registry.clear();
  registry.register_text("typed, nowhere in particular");
  registry.register_occluder(0, 0, 800, 600);
  CHECK(registry.contains("typed, nowhere in particular"));
  registry.clear();
}

int main() { return ui_test::run_registered_tests("E2E text occlusion"); }

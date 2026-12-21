// Process reuse, hanabi #647: a planted leak in script A is not visible to
// script B, through the real runner's batch boundary.
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/e2e_testing.h>
#include <afterhours/src/plugins/ui/world_reset.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::testing;
using ui_test::TestInputAction;

namespace {
struct Secret : BaseComponent {
  int value = 42;
};
struct AppState : BaseComponent {
  int boots = 0;
};

void boot_app(int boots) {
  Entity &e = EntityHelper::createPermanentEntity();
  e.addComponent<AppState>().boots = boots;
  EntityHelper::registerSingleton<AppState>(e);
}
size_t secrets() {
  size_t n = 0;
  for (auto *coll : {&EntityHelper::get_default_collection(),
                     &UICollectionHolder::get().collection}) {
    coll->merge_entity_arrays();
    for (const auto &e : coll->get_entities())
      if (e && e->has<Secret>()) ++n;
  }
  return n;
}
void fresh_process_shape() {
  // Each case starts from a reset world, as a script would.
  reset_world<TestInputAction>({.on_reset = [] { boot_app(1); }});
}
} // namespace

TEST(a_world_dies_whole_and_the_device_state_stays) {
  fresh_process_shape();
  auto *fm = EntityHelper::get_singleton_cmp<FontManager>();
  CHECK(fm != nullptr);
  if (!fm) return;
  fm->load_font("kept_face", get_default_font());
  Entity &secret = EntityHelper::createEntity();
  secret.addComponent<Secret>();
  EntityHelper::get_default_collection().merge_entity_arrays();
  // Touch a query so the membership cache owns it, then hold only a weak
  // observer: a reset that leaves the cache standing keeps the entity.
  (void)EntityQuery().whereHasComponent<Secret>().gen();
  std::weak_ptr<Entity> weak =
      EntityHelper::getEntityAsSharedPtr(secret);
  auto *ctx = EntityHelper::get_singleton_cmp<UIContext<TestInputAction>>();
  CHECK(ctx != nullptr);
  if (ctx) ctx->focus_id = 999;
  capture::enable();
  capture::record("rectangle", RectangleType{0, 0, 1, 1}, ColorType{});
  capture::disable();
  CHECK(secrets() == 1);

  Entity &root = reset_world<TestInputAction>(
      {.on_reset = [] { boot_app(2); }});
  CHECK(secrets() == 0);
  CHECK(weak.expired());
  CHECK(capture::calls().empty());
  CHECK(EntityHelper::get_singleton_cmp<AppState>()->boots == 2);
  CHECK(EntityHelper::get_singleton_cmp<FontManager>()->fonts.contains(
      "kept_face"));
  auto *fresh = EntityHelper::get_singleton_cmp<UIContext<TestInputAction>>();
  CHECK(fresh != nullptr && fresh->focus_id != 999);
  CHECK(root.has<UIComponent>());
  // Ids start again, so a rebuilt world is the world a fresh process builds.
  CHECK(root.id == 0);
}

TEST(fonts_can_be_dropped_instead) {
  fresh_process_shape();
  EntityHelper::get_singleton_cmp<FontManager>()->load_font(
      "dropped_face", get_default_font());
  reset_world<TestInputAction>({.keep_fonts = false});
  CHECK(!EntityHelper::get_singleton_cmp<FontManager>()->fonts.contains(
      "dropped_face"));
  CHECK(EntityHelper::get_singleton_cmp<FontManager>()->fonts.contains(
      UIComponent::DEFAULT_FONT));
}

TEST(script_b_cannot_see_script_a) {
  fresh_process_shape();
  const auto dir =
      std::filesystem::temp_directory_path() /
      ("afterhours-world-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directory(dir);
  std::ofstream(dir / "a_plants.e2e") << "plant_leak\n";
  std::ofstream(dir / "b_checks.e2e") << "expect_no_leak\n";

  E2ERunner runner;
  int resets = 0;
  std::string next_name;
  runner.set_between_scripts_callback([&](const E2ERunner::ScriptInfo &next) {
    ++resets;
    next_name = next.name;
    reset_world<TestInputAction>(
        {.on_reset = [&] { boot_app(2); }});
  });
  runner.load_scripts_from_directory(dir.string());

  SystemManager systems;
  bool planted = false, checked = false;
  register_command(systems, "plant_leak", [&](PendingE2ECommand &cmd) {
    EntityHelper::createEntity().addComponent<Secret>();
    UICollectionHolder::get().collection.createEntity().addComponent<Secret>();
    EntityHelper::get_singleton_cmp<AppState>()->boots = 999;
    planted = true;
    cmd.consume();
  });
  register_command(systems, "expect_no_leak", [&](PendingE2ECommand &cmd) {
    checked = true;
    const bool clean =
        secrets() == 0 &&
        EntityHelper::get_singleton_cmp<AppState>()->boots == 2 &&
        EntityHelper::get_singleton_cmp<UIContext<TestInputAction>>() !=
            nullptr;
    if (clean)
      cmd.consume();
    else
      cmd.fail("script B can see script A");
  });
  register_unknown_handler(systems);
  register_cleanup(systems);

  for (int frame = 0; frame < 600 && !runner.is_finished(); ++frame) {
    runner.tick(1.f / 60.f);
    EntityHelper::get_default_collection().merge_entity_arrays();
    systems.run(1.f / 60.f);
  }
  std::filesystem::remove_all(dir);
  CHECK(planted && checked);
  CHECK(resets == 1); // between, not after the last script
  CHECK(next_name == "b_checks");
  CHECK(runner.is_finished());
  CHECK(!runner.has_failed());
  CHECK(runner.results().size() == 2);
  for (const auto &r : runner.results()) CHECK(r.passed);
}

TEST(the_same_batch_without_a_reset_does_leak) {
  // The negative control: without the hook the planted secret is exactly
  // what script B sees, so the case above is measuring the reset.
  fresh_process_shape();
  const auto dir =
      std::filesystem::temp_directory_path() /
      ("afterhours-world-leak-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::create_directory(dir);
  std::ofstream(dir / "a_plants.e2e") << "plant_leak\n";
  std::ofstream(dir / "b_checks.e2e") << "expect_leak\n";
  E2ERunner runner;
  runner.load_scripts_from_directory(dir.string());
  SystemManager systems;
  register_command(systems, "plant_leak", [](PendingE2ECommand &cmd) {
    EntityHelper::createEntity().addComponent<Secret>();
    cmd.consume();
  });
  bool saw = false;
  register_command(systems, "expect_leak", [&](PendingE2ECommand &cmd) {
    saw = secrets() == 1;
    cmd.consume();
  });
  register_unknown_handler(systems);
  register_cleanup(systems);
  for (int frame = 0; frame < 600 && !runner.is_finished(); ++frame) {
    runner.tick(1.f / 60.f);
    EntityHelper::get_default_collection().merge_entity_arrays();
    systems.run(1.f / 60.f);
  }
  std::filesystem::remove_all(dir);
  CHECK(saw);
}

int main() { return ui_test::run_registered_tests("world_reset_test"); }

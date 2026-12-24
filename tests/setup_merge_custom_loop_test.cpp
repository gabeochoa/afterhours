// setup_merge_custom_loop_test.cpp
// The piecemeal setup path merges too. init_ui_plugin(), the custom-loop
// registration helpers and the layered input singletons each had the same
// hole as setup_with_resolution(), and a game ordering its own systems
// shouldn't have to know which one merge it still owes.
//
// Separate binary from setup_merge_singletons_test because setup creates
// permanent singletons and can only run once per process.

#ifndef AFTER_HOURS_USE_NONE
#define AFTER_HOURS_USE_NONE 1
#endif
#define FMT_HEADER_ONLY
#include <fmt/format.h>
#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui.h>
#include <afterhours/ah.h>

#include <cstdio>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

template <typename T> static size_t in_default() {
  return EntityQuery<>().whereHasComponent<T>().gen().size();
}
template <typename T> static size_t in_ui() {
  return EntityQuery<>(ui::UICollectionHolder::get().collection)
      .whereHasComponent<T>()
      .gen()
      .size();
}

enum struct Layer { Game };

int main() {
  printf("=== piecemeal setup merges its singletons ===\n\n");

  // A UI entity pending before init runs, the way a screen built during
  // startup would be. Init's merge promotes it rather than losing it, and
  // one already marked for cleanup is dropped exactly as any later merge
  // would drop it.
  auto &ui_coll = ui::UICollectionHolder::get().collection;
  Entity &pending_ui = ui_coll.createEntity();
  pending_ui.addComponent<ui::UIComponentDebug>("pending");
  const EntityID pending_id = pending_ui.id;
  Entity &doomed = ui_coll.createEntity();
  doomed.cleanup = true;

  layered_input<Layer>::add_singleton_components(
      EntityHelper::createPermanentEntity(),
      std::map<Layer, std::map<int, input::ValidInputs>>{}, Layer::Game);
  CHECK(in_default<input::InputCollector>() == 1);
  CHECK(in_default<ProvidesLayeredInputMapping<Layer>>() == 1);
  CHECK(EntityHelper::get_temp().empty());

  Entity &root = ui::init_ui_plugin<ui::DefaultAction>();
  CHECK(in_ui<ui::DefaultUIContext>() == 1);
  CHECK(in_default<ui::DefaultUIContext>() == 1);
  CHECK(in_ui<ui::TextMeasureCache>() == 1);
  CHECK(ui_coll.get_temp().empty());
  CHECK(EntityHelper::get_temp().empty());
  CHECK(ui::UICollectionHolder::getEntityForID(pending_id).valid());
  CHECK(root.has<ui::DefaultUIContext>());

  // register_post_layout_systems makes the TooltipState on this path.
  SystemManager systems;
  ui::register_layout_systems<ui::DefaultAction>(systems);
  ui::register_post_layout_systems<ui::DefaultAction>(systems);
  CHECK(in_default<ui::TooltipState>() == 1);
  CHECK(EntityHelper::get_temp().empty());

  // The bare overloads, on entities of their own.
  window_manager::add_singleton_components(
      EntityHelper::createPermanentEntity());
  CHECK(in_default<window_manager::ProvidesCurrentResolution>() == 1);
  CHECK(EntityHelper::get_temp().empty());

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}

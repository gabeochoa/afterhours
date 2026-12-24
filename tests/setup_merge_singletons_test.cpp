// Probe registered before setup, so nothing merges on its behalf first.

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

struct Marker : BaseComponent {};

static size_t g_first_frame_collector = 0, g_first_frame_context = 0,
              g_first_frame_tooltip = 0, g_first_frame_resolution = 0;

struct FirstFrameProbe : System<> {
  bool should_iterate() const override { return false; }
  void once(float) override {
    g_first_frame_collector = in_default<input::InputCollector>();
    g_first_frame_context = in_default<ui::DefaultUIContext>();
    g_first_frame_tooltip = in_default<ui::TooltipState>();
    g_first_frame_resolution =
        in_default<window_manager::ProvidesCurrentResolution>();
  }
};

int main() {
  printf("=== setup merges its singletons ===\n\n");

  Entity &pending = EntityHelper::createEntity();
  pending.addComponent<Marker>();
  const EntityID pending_id = pending.id;

  input::add_singleton_components(EntityHelper::createPermanentEntity(),
                                  input::ProvidesInputMapping::GameMapping{});
  CHECK(in_default<input::InputCollector>() == 1);
  CHECK(in_default<input::ProvidesInputMapping>() == 1);
  CHECK(EntityHelper::get_temp().empty());
  CHECK(in_default<Marker>() == 1);
  CHECK(EntityHelper::getEntityForIDEnforce(pending_id).id == pending_id);

  window_manager::add_singleton_components(
      EntityHelper::createPermanentEntity(), {800, 600}, 60);
  CHECK(in_default<window_manager::ProvidesCurrentResolution>() == 1);
  CHECK(EntityHelper::get_temp().empty());

  SystemManager systems;
  systems.register_update_system(std::make_unique<FirstFrameProbe>());
  Entity &root = ui::setup_with_resolution<>(systems, {800, 600});

  CHECK(in_ui<ui::DefaultUIContext>() == 1);
  CHECK(in_default<ui::DefaultUIContext>() == 1);
  CHECK(in_ui<ui::FontManager>() == 1);
  CHECK(in_default<ui::TooltipState>() == 1);
  CHECK(ui::UICollectionHolder::get().collection.get_temp().empty());
  CHECK(EntityHelper::get_temp().empty());
  CHECK(root.has<ui::DefaultUIContext>());
  CHECK(&ui::UICollectionHolder::getEntityForIDEnforce(root.id) == &root);

  systems.run(1.f / 60.f);
  CHECK(g_first_frame_collector == 1);
  CHECK(g_first_frame_context == 1);
  CHECK(g_first_frame_tooltip == 1);
  CHECK(g_first_frame_resolution == 1);

  SystemManager more;
  ui::register_after_ui_updates<ui::DefaultAction>(more);
  CHECK(in_default<ui::TooltipState>() == 1);
  CHECK(EntityHelper::get_temp().empty());

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) &&    \
    !defined(AFTER_HOURS_USE_METAL) && !defined(AFTER_HOURS_USE_VULKAN) &&     \
    !defined(AFTER_HOURS_USE_NONE)
#define AFTER_HOURS_USE_NONE 1
#endif

#include "../../../../ah.h"
#include "../../../../src/plugins/ui/component_init.h"
#include "../../../../src/plugins/ui/imm_components.h"
#include "../../../../src/plugins/ui/breadcrumbs.h"

#include <array>
#include <cstdio>
#include <string>
#include <string_view>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

enum struct InputAction {
  None,
  WidgetMod,
  WidgetNext,
  WidgetBack,
  WidgetPress,
  WidgetUp,
  WidgetDown,
  WidgetLeft,
  WidgetRight,
  TextBackspace,
  TextDelete,
  TextHome,
  TextEnd,
  TextSelectAll,
  TextCopy,
  TextCut,
  TextPaste,
  TextUndo,
  TextRedo,
  TextSelectLeft,
  TextSelectRight,
  TextWordLeft,
  TextWordRight,
  TextDeleteWordBack,
  TextDeleteWordForward,
  MenuBack,
};

int main() {
  EntityCollection &coll = UICollectionHolder::get().collection;
  imm::clear_existing_ui_elements();

  if (!EntityHelper::has_singleton<TextMeasureCache>()) {
    Entity &tm = EntityHelper::createPermanentEntity();
    auto &cache = tm.addComponent<TextMeasureCache>();
    cache.set_measure_function([](std::string_view text, std::string_view,
                                  float font_size,
                                  float) -> Vector2Type {
      return {static_cast<float>(text.size()) * font_size * 0.5f, font_size};
    });
    EntityHelper::registerSingleton<TextMeasureCache>(tm);
  }
  if (!EntityHelper::has_singleton<
          window_manager::ProvidesCurrentResolution>()) {
    Entity &res = EntityHelper::createPermanentEntity();
    res.addComponent<window_manager::ProvidesCurrentResolution>(
        window_manager::Resolution{800, 600});
    EntityHelper::registerSingleton<
        window_manager::ProvidesCurrentResolution>(res);
  }

  Entity &ctx_entity = coll.createEntity();
  auto &ctx = ctx_entity.addComponent<UIContext<InputAction>>();
  ctx.screen_width = 800;
  ctx.screen_height = 600;

  Entity &root = coll.createEntity();
  root.addComponent<UIComponent>(root.id);
  root.addComponent<AutoLayoutRoot>();
  root.get<UIComponent>().set_desired_width(pixels(800));
  root.get<UIComponent>().set_desired_height(pixels(600));

  const std::array<std::string_view, 4> trail{"Home", "Library", "Books",
                                              "Dune"};
  size_t current = 2;
  Entity *crumbs = nullptr;

  auto build = [&](ComponentConfig config = ComponentConfig{}) {
    imm::ui_build_frame++; // each build here is its own frame
    coll.merge_entity_arrays();
    for (const auto &e : coll.get_entities())
      if (e && e->has<UIComponent>())
        e->get<UIComponent>().children.clear();
    auto result = breadcrumbs(ctx, mk(root, 0), trail, current, config);
    coll.merge_entity_arrays();
    crumbs = &result.ent();
    return static_cast<bool>(result);
  };

  auto find = [&](const std::string &name) -> Entity * {
    Entity *found = nullptr;
    for (const auto &e : coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        found = e.get();
    return found;
  };

  auto click = [&](const std::string &name) {
    Entity *target = find(name);
    if (!target || !target->has<HasClickListener>())
      return false;
    target->get<HasClickListener>().down = true;
    bool changed = build();
    target->get<HasClickListener>().down = false;
    return changed;
  };

  int failures = 0;
  auto expect = [&](size_t want, const char *what) {
    std::printf("%s -> %s\n", what, trail[current].data());
    if (current != want) {
      std::printf("expected %s\n", trail[want].data());
      failures++;
    }
  };

  build();
  expect(2, "start");
  if (!click("breadcrumb_0")) {
    std::printf("ancestor click did not report a change\n");
    failures++;
  }
  expect(0, "ancestor click");
  if (!click("breadcrumb_3")) {
    std::printf("later click did not report a change\n");
    failures++;
  }
  expect(3, "later click");

  Entity *current_crumb = find("breadcrumb_current");
  if (!current_crumb || current_crumb->has<HasClickListener>()) {
    std::printf("current crumb should be non-interactive\n");
    failures++;
  }
  if (build()) {
    std::printf("rebuild with no click should not report a change\n");
    failures++;
  }
  expect(3, "current no-op");

  for (const auto &e : coll.get_entities())
    if (e)
      e->cleanup = true;
  coll.cleanup();
  imm::clear_existing_ui_elements();

  if (failures != 0) {
    std::printf("breadcrumbs example: %d failures\n", failures);
    return 1;
  }
  std::printf("breadcrumbs example: ok\n");
  return 0;
}

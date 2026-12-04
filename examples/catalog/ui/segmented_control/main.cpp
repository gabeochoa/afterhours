#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) &&    \
    !defined(AFTER_HOURS_USE_METAL) && !defined(AFTER_HOURS_USE_VULKAN) &&     \
    !defined(AFTER_HOURS_USE_NONE)
#define AFTER_HOURS_USE_NONE 1
#endif

#include "../../../../ah.h"
#include "../../../../src/plugins/ui/component_init.h"
#include "../../../../src/plugins/ui/imm_components.h"

#include <array>
#include <cstdio>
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

  const std::array<std::string_view, 3> options{"Day", "Week", "Month"};
  size_t selected = 0;
  Entity *control = nullptr;

  auto build = [&]() {
    for (const auto &e : coll.get_entities())
      if (e && e->has<UIComponent>())
        e->get<UIComponent>().children.clear();
    auto result = segmented_control(ctx, mk(root, 0), options, selected,
                                    ComponentConfig{}.with_size(
                                        ComponentSize{pixels(600), pixels(40)}));
    control = &result.ent();
    return static_cast<bool>(result);
  };

  auto click_child = [&](size_t pos) {
    Entity &target = UICollectionHolder::getEntityForID(
                         control->get<UIComponent>().children[pos])
                         .asE();
    target.get<HasClickListener>().down = true;
    bool changed = build();
    target.get<HasClickListener>().down = false;
    return changed;
  };

  int failures = 0;
  auto expect = [&](size_t want, const char *what, bool changed,
                    bool want_changed) {
    std::printf("%s -> selected %zu\n", what, selected);
    if (selected != want || changed != want_changed) {
      std::printf("expected selected %zu, changed %d\n", want,
                  static_cast<int>(want_changed));
      failures++;
    }
  };

  expect(0, "start", build(), false);
  expect(2, "click Month", click_child(2), true);
  expect(2, "click Month again", click_child(2), false);
  expect(1, "click Week", click_child(1), true);

  for (const auto &e : coll.get_entities())
    if (e)
      e->cleanup = true;
  coll.cleanup();
  imm::clear_existing_ui_elements();

  if (failures != 0) {
    std::printf("segmented_control example: %d failures\n", failures);
    return 1;
  }
  std::printf("segmented_control example: ok\n");
  return 0;
}

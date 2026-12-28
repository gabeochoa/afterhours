#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) &&    \
    !defined(AFTER_HOURS_USE_METAL) && !defined(AFTER_HOURS_USE_VULKAN) &&     \
    !defined(AFTER_HOURS_USE_NONE)
#define AFTER_HOURS_USE_NONE 1
#endif

#include "../../../../ah.h"
#include "../../../../src/plugins/ui/component_init.h"
#include "../../../../src/plugins/ui/imm_components.h"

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

  int value = 0;
  Entity *rating_root = nullptr;
  bool allow_clear = true;

  auto build = [&](bool clear_allowed) {
    allow_clear = clear_allowed;
    for (const auto &e : coll.get_entities())
      if (e && e->has<UIComponent>())
        e->get<UIComponent>().children.clear();
    auto result = rating(ctx, mk(root, 0), value, 5,
                         ComponentConfig{}
                             .with_size(ComponentSize{pixels(220), pixels(44)}),
                         allow_clear);
    rating_root = &result.ent();
    return static_cast<bool>(result);
  };

  auto click_star = [&](size_t i) {
    Entity &target = UICollectionHolder::getEntityForID(
                         rating_root->get<UIComponent>().children[i])
                         .asE();
    target.get<HasClickListener>().down = true;
    build(allow_clear);
    target.get<HasClickListener>().down = false;
  };

  int failures = 0;
  auto expect = [&](int want, const char *what) {
    std::printf("%s -> %d\n", what, value);
    if (value != want) {
      std::printf("expected %d\n", want);
      failures++;
    }
  };

  build(true);
  expect(0, "start");
  click_star(2);
  expect(3, "click star 3");
  click_star(2);
  expect(0, "click top star clears");
  build(false);
  click_star(4);
  expect(5, "click star 5 (no clear)");
  click_star(4);
  expect(5, "click top star kept when no clear");
  value = 2;
  build(true);
  expect(2, "external value");

  for (const auto &e : coll.get_entities())
    if (e)
      e->cleanup = true;
  coll.cleanup();
  imm::clear_existing_ui_elements();

  if (failures != 0) {
    std::printf("rating example: %d failures\n", failures);
    return 1;
  }
  std::printf("rating example: ok\n");
  return 0;
}

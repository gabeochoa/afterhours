#pragma once
// A host enum that names no text actions, shared by the fallback keymap tests.
// Include after ui_test_harness.h and the input injector.
namespace bare_text {
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::testing;
using KC = input::KeyChord;

enum struct BareAction {
  None, WidgetMod, WidgetNext, WidgetBack, WidgetPress, WidgetUp,
  WidgetDown, WidgetLeft, WidgetRight, MenuBack,
};

struct BareHarness {
  EntityCollection &coll = UICollectionHolder::get().collection;
  UIContext<BareAction> *ctx = nullptr;
  Entity *root_entity = nullptr;
  BareHarness() {
    imm::clear_existing_ui_elements();
    if (!EntityHelper::has_singleton<TextMeasureCache>()) {
      Entity &tm = EntityHelper::createPermanentEntity();
      tm.addComponent<TextMeasureCache>().set_measure_function(
          [](std::string_view text, std::string_view, float font_size, float) {
            return Vector2Type{static_cast<float>(text.size()) * font_size *
                                   0.5f,
                               font_size};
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
    ctx = &coll.createEntity().addComponent<UIContext<BareAction>>();
    ctx->screen_width = 800;
    ctx->screen_height = 600;
    root_entity = &coll.createEntity();
    root_entity->addComponent<UIComponent>(root_entity->id);
    root_entity->addComponent<AutoLayoutRoot>();
    root_entity->get<UIComponent>().set_desired_width(pixels(800));
    root_entity->get<UIComponent>().set_desired_height(pixels(600));
  }
  ~BareHarness() {
    input_injector::reset_all();
    for (const auto &e : coll.get_entities())
      if (e) e->cleanup = true;
    coll.cleanup();
    imm::clear_existing_ui_elements();
  }
  void begin_frame() {
    coll.merge_entity_arrays();
    for (const auto &e : coll.get_entities())
      if (e && e->has<UIComponent>()) e->get<UIComponent>().children.clear();
  }
  void layout_only() {
    coll.merge_entity_arrays();
    EntityID max_id = 0;
    for (const auto &e : coll.get_entities())
      if (e) max_id = std::max(max_id, e->id);
    std::vector<Entity *> mapping(static_cast<size_t>(max_id) + 1, nullptr);
    for (const auto &e : coll.get_entities())
      if (e) mapping[static_cast<size_t>(e->id)] = e.get();
    AutoLayout::autolayout(root_entity->get<UIComponent>(), {800, 600},
                           mapping, false, 1.0f);
  }
  Entity *find(const char *name) {
    for (const auto &e : coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        return e.get();
    return nullptr;
  }
};

inline void press_chord(KC chord) {
  input_injector::reset_all();
  const std::pair<uint8_t, int> mod_keys[] = {
      {KC::MOD_SHIFT, keys::LEFT_SHIFT},
      {KC::MOD_CTRL, keys::LEFT_CONTROL},
      {KC::MOD_ALT, keys::LEFT_ALT},
      {KC::MOD_SUPER, keys::LEFT_SUPER}};
  for (auto [bit, key] : mod_keys)
    if (chord.required_modifiers & bit) input_injector::set_key_held(key);
  input_injector::set_key_down(chord.key);
  input_injector::reset_frame();
}

} // namespace bare_text

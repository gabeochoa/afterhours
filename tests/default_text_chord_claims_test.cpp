// Gap #649: a library default text chord claims its key.
//
// The integration half is the point. A host enum with the bare bindings
// every app has -- arrows, Backspace, Delete -- and no name for the select,
// word or line actions, driven through real input collection, the real
// BeginUIContextManager and the real widgets. Suppression checked on a
// hand-built list would pass a version no system ever registered claims
// with, and a widget fed by hand would pass a version collection never
// suppressed.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/input_injector.h>
#include <afterhours/src/plugins/e2e_testing/runner.h>
#include <afterhours/src/plugins/ui/systems.h>
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using namespace afterhours::testing;

enum struct HostAction {
  None,
  WidgetMod,
  WidgetNext,
  WidgetBack,
  WidgetPress,
  WidgetUp,
  WidgetDown,
  WidgetLeft,
  WidgetRight,
  MenuBack,
  TextBackspace,
  TextDelete,
};

namespace {

#if defined(__APPLE__)
constexpr uint8_t PRIMARY = input::KeyChord::MOD_SUPER;
#else
constexpr uint8_t PRIMARY = input::KeyChord::MOD_CTRL;
#endif
constexpr uint8_t SHIFT = input::KeyChord::MOD_SHIFT;

bool claims_contain(const std::vector<input::KeyChord> &claims, int key,
                    uint8_t mods) {
  for (const auto &c : claims)
    if (c.key == key && c.required_modifiers == mods)
      return true;
  return false;
}

struct Harness {
  EntityCollection &coll = UICollectionHolder::get().collection;
  UIContext<HostAction> *ctx = nullptr;
  Entity *ctx_entity = nullptr;
  Entity *root_entity = nullptr;
  // Constructed with the harness, as setup constructs it: this is what
  // registers the claims, before any collection below.
  BeginUIContextManager<HostAction> begin;
  input::InputSystem collect;

  Harness() {
    imm::clear_existing_ui_elements();
    if (!EntityHelper::has_singleton<TextMeasureCache>()) {
      Entity &tm = EntityHelper::createPermanentEntity();
      auto &cache = tm.addComponent<TextMeasureCache>();
      cache.set_measure_function([](std::string_view text, std::string_view,
                                    float font_size, float) {
        return Vector2Type{static_cast<float>(text.size()) * font_size * 0.5f,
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
    if (!EntityHelper::has_singleton<input::InputCollector>())
      input::add_singleton_components(EntityHelper::createPermanentEntity(),
                                      input::ProvidesInputMapping::GameMapping{});
    // The bare bindings, permissive, as default_keymap spells them.
    auto &mapping =
        EntityHelper::get_singleton_cmp<input::ProvidesInputMapping>()->mapping;
    mapping = {
        {static_cast<int>(HostAction::WidgetLeft), {keys::LEFT}},
        {static_cast<int>(HostAction::WidgetRight), {keys::RIGHT}},
        {static_cast<int>(HostAction::WidgetUp), {keys::UP}},
        {static_cast<int>(HostAction::WidgetDown), {keys::DOWN}},
        {static_cast<int>(HostAction::TextBackspace), {keys::BACKSPACE}},
        {static_cast<int>(HostAction::TextDelete), {keys::DELETE_KEY}},
    };

    ctx_entity = &coll.createEntity();
    ctx = &ctx_entity->addComponent<UIContext<HostAction>>();
    ctx->screen_width = 800;
    ctx->screen_height = 600;
    root_entity = &coll.createEntity();
    root_entity->addComponent<UIComponent>(root_entity->id);
    root_entity->addComponent<AutoLayoutRoot>();
    root_entity->get<UIComponent>().set_desired_width(pixels(800));
    root_entity->get<UIComponent>().set_desired_height(pixels(600));
  }
  ~Harness() {
    input_injector::reset_all();
    for (const auto &e : coll.get_entities())
      if (e)
        e->cleanup = true;
    coll.cleanup();
    imm::clear_existing_ui_elements();
  }

  input::InputCollector &collector() {
    return *EntityHelper::get_singleton_cmp<input::InputCollector>();
  }

  // One frame in the order an app runs it: collect input, begin the UI
  // context off the collector, build the widget, lay out.
  template <typename Build> void frame(Build &&build) {
    Entity &input_entity = EntityHelper::get_singleton<input::InputCollector>();
    collect.for_each_with(
        input_entity, collector(),
        *EntityHelper::get_singleton_cmp<input::ProvidesMaxGamepadID>(),
        *EntityHelper::get_singleton_cmp<input::ProvidesInputMapping>(),
        1.f / 60.f);
    begin.for_each_with(*ctx_entity, *ctx, 1.f / 60.f);
    coll.merge_entity_arrays();
    for (const auto &e : coll.get_entities())
      if (e && e->has<UIComponent>())
        e->get<UIComponent>().children.clear();
    build();
    coll.merge_entity_arrays();
    auto &entities = coll.get_entities();
    EntityID max_id = 0;
    for (const auto &e : entities)
      if (e)
        max_id = std::max(max_id, e->id);
    std::vector<Entity *> mapping(static_cast<size_t>(max_id) + 1, nullptr);
    for (const auto &e : entities)
      if (e)
        mapping[static_cast<size_t>(e->id)] = e.get();
    AutoLayout::autolayout(root_entity->get<UIComponent>(), {800, 600},
                           mapping, false, 1.0f);
  }
};

void press_chord(int key, uint8_t mods) {
  input_injector::reset_all();
  const std::pair<uint8_t, int> mod_keys[] = {
      {input::KeyChord::MOD_SHIFT, keys::LEFT_SHIFT},
      {input::KeyChord::MOD_CTRL, keys::LEFT_CONTROL},
      {input::KeyChord::MOD_ALT, keys::LEFT_ALT},
      {input::KeyChord::MOD_SUPER, keys::LEFT_SUPER},
  };
  for (auto [bit, mod_key] : mod_keys)
    if (mods & bit)
      input_injector::set_key_held(mod_key);
  input_injector::set_key_down(key);
  input_injector::reset_frame();
}

bool collected(const std::vector<input::ActionDone> &actions,
               HostAction action) {
  for (const auto &a : actions)
    if (a.action == static_cast<int>(action))
      return true;
  return false;
}

} // namespace

TEST(the_claims_are_the_modifier_chords_the_host_left) {
  const auto claims = text_input::default_text_chord_claims<HostAction>();
  CHECK(claims_contain(claims, keys::LEFT, SHIFT));
  CHECK(claims_contain(claims, keys::A, PRIMARY));
#if defined(__APPLE__)
  CHECK(claims_contain(claims, keys::BACKSPACE, PRIMARY));
  CHECK(claims_contain(claims, keys::LEFT, PRIMARY)); // line start
#endif
  // Bare keys claim nothing: Backspace is a field's delete while it has
  // focus and WidgetBack elsewhere, and a claim would settle that globally.
  for (const auto &c : claims)
    CHECK(c.required_modifiers != 0);

  // Naming an action takes it back, bound or deliberately unbound.
  enum struct Named { None, TextSelectLeft, TextSelectRight };
  const auto named = text_input::default_text_chord_claims<Named>();
  CHECK(!claims_contain(named, keys::LEFT, SHIFT));
  CHECK(!claims_contain(named, keys::RIGHT, SHIFT));
}

TEST(a_claim_is_live_only_on_the_press_it_would_act_on) {
  const std::vector<input::KeyChord> claims = {
      input::KeyChord{keys::BACKSPACE, PRIMARY}};
  auto bare = [] {
    return std::vector<input::ActionDone>{input::ActionDone(
        input::DeviceMedium::Keyboard, 0,
        static_cast<int>(HostAction::TextBackspace), 1.f, 0.f,
        keys::BACKSPACE, 0, false)};
  };
  auto pressed = [](int key) { return key == keys::BACKSPACE; };

  auto actions = bare();
  input::suppress_permissive_duplicates(actions, claims, PRIMARY, pressed);
  CHECK(actions.empty());

  // An extra modifier is a chord nobody handles; the bare key is not taken
  // away for it.
  actions = bare();
  input::suppress_permissive_duplicates(
      actions, claims, static_cast<uint8_t>(PRIMARY | SHIFT), pressed);
  CHECK(actions.size() == 1);

  // Nor is a held key claimed in the pressed list.
  actions = bare();
  input::suppress_permissive_duplicates(actions, claims, PRIMARY,
                                        [](int) { return false; });
  CHECK(actions.size() == 1);

  // An explicit host chord on the same keys is the host's and stays.
  actions = {input::ActionDone(input::DeviceMedium::Keyboard, 0, 99, 1.f, 0.f,
                               keys::BACKSPACE, PRIMARY, true)};
  input::suppress_permissive_duplicates(actions, claims, PRIMARY, pressed);
  CHECK(actions.size() == 1);
}

TEST(shift_left_selects_one_character_in_a_field) {
  Harness h;
  std::string value = "abcdef";
  Entity *field = nullptr;
  auto build = [&] {
    field = &imm::text_input(
                 *h.ctx, mk(*h.root_entity, 0), value,
                 ComponentConfig{}.with_size({pixels(300), pixels(60)}))
                 .ent();
  };
  h.frame(build);
  h.ctx->set_focus(field->id);
  h.frame(build); // gaining focus selects all; let that land first
  auto &state = field->get<text_input::HasTextInputState>();
  state.clear_selection();
  state.cursor_position = value.size();

  press_chord(keys::LEFT, SHIFT);
  h.frame(build);
  CHECK(!collected(h.collector().inputs_pressed, HostAction::WidgetLeft));
  CHECK(!collected(h.collector().inputs, HostAction::WidgetLeft));
  CHECK(!collected(h.collector().inputs_pressed_repeat,
                   HostAction::WidgetLeft));
  CHECK(state.selection_start() == 5);
  CHECK(state.selection_end() == 6);

  // The bare arrow is still the host's.
  input_injector::reset_all();
  state.clear_selection();
  state.cursor_position = 6;
  press_chord(keys::LEFT, 0);
  h.frame(build);
  CHECK(state.cursor_position == 5);
  CHECK(!state.has_selection());
}

TEST(shift_left_selects_one_character_in_a_text_area_too) {
  Harness h;
  std::string value = "abcdef";
  Entity *area = nullptr;
  auto build = [&] {
    area = &text_input::text_area(
                *h.ctx, mk(*h.root_entity, 0), value,
                ComponentConfig{}.with_size({pixels(300), pixels(120)}))
                .ent();
  };
  h.frame(build);
  h.ctx->set_focus(area->id);
  auto &state = area->get<text_input::HasTextAreaState>();
  state.cursor_position = value.size();

  press_chord(keys::LEFT, SHIFT);
  h.frame(build);
  CHECK(state.selection_start() == 5);
  CHECK(state.selection_end() == 6);
}

TEST(the_line_kill_does_not_also_eat_the_newline) {
  Harness h;
  std::string value = "first\nsecond line";
  Entity *area = nullptr;
  auto build = [&] {
    area = &text_input::text_area(
                *h.ctx, mk(*h.root_entity, 0), value,
                ComponentConfig{}.with_size({pixels(300), pixels(120)}))
                .ent();
  };
  h.frame(build);
  h.ctx->set_focus(area->id);
  area->get<text_input::HasTextAreaState>().cursor_position = value.size();

#if defined(__APPLE__)
  press_chord(keys::BACKSPACE, PRIMARY);
#else
  press_chord(keys::BACKSPACE,
              static_cast<uint8_t>(input::KeyChord::MOD_CTRL | SHIFT));
#endif
  h.frame(build);
  CHECK(!collected(h.collector().inputs_pressed, HostAction::TextBackspace));
  CHECK(value == "first\n");

  // And bare Backspace still deletes, newline included, when it is bare.
  input_injector::reset_all();
  press_chord(keys::BACKSPACE, 0);
  h.frame(build);
  CHECK(value == "first");
}

TEST(select_all_uses_the_platform_primary_modifier) {
  const auto path = std::filesystem::temp_directory_path() /
                    "afterhours_select_all_test.e2e";
  {
    std::ofstream out(path);
    out << "select_all\n";
  }
  const auto commands = parse_script(path.string());
  std::filesystem::remove(path);
  CHECK(commands.size() == 1);
  if (commands.size() != 1)
    return;
  CHECK(commands[0].name == "key");
#if defined(__APPLE__)
  CHECK(commands[0].args.at(0) == "CMD+A");
  CHECK(parse_key_combo(commands[0].args.at(0)).super);
#else
  CHECK(commands[0].args.at(0) == "CTRL+A");
  CHECK(parse_key_combo(commands[0].args.at(0)).ctrl);
#endif
  CHECK(parse_key_combo(commands[0].args.at(0)).key == keys::A);
}

int main() {
  return ui_test::run_registered_tests("default text chord claims");
}

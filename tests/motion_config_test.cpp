#define AFTER_HOURS_USE_NONE

#include <afterhours/src/plugins/ui_motion.h>
#include <afterhours/src/plugins/animation_presets/basic_presets.h>

#include <cmath>
#include <cstdio>
#include <string>

using namespace afterhours;
using namespace afterhours::ui_motion;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static constexpr size_t kScale = static_cast<size_t>(MotionProperty::Scale);
static constexpr size_t kOpacity =
    static_cast<size_t>(MotionProperty::Opacity);
static constexpr size_t kTx = static_cast<size_t>(MotionProperty::TranslateX);

static bool is_spring(const motion::Mode &m, float response) {
  return std::holds_alternative<motion::Spring>(m) &&
         std::fabs(std::get<motion::Spring>(m).response - response) < 1e-6f;
}

int main() {
  printf("Running motion config tests...\n\n");

  const motion::Spring hover_spring{.response = 0.11f};
  const motion::Spring press_spring{.response = 0.22f};
  const motion::Spring focus_spring{.response = 0.33f};

  {
    std::vector<MotionRule> rules{
        {MotionTrigger::Hover, {.scale = 1.05f}, hover_spring}};
    HasMotionState st;
    auto t = resolve_motion(rules, {}, st);
    check(t[kScale].set && t[kScale].value == 1.f,
          "no hover: scale targets its rest of 1");
    check(!t[kOpacity].set && !t[kTx].set,
          "properties no rule mentions are left alone");
    t = resolve_motion(rules, {.hot = true}, st);
    check(t[kScale].value == 1.05f && is_spring(t[kScale].mode, 0.11f),
          "hover on: scale targets 1.05 with the hover spring");
    t = resolve_motion(rules, {}, st);
    check(t[kScale].value == 1.f && is_spring(t[kScale].mode, 0.11f),
          "hover off: back to rest along the same spring");
  }

  {
    std::vector<MotionRule> rules{
        {MotionTrigger::Focus, {.scale = 1.02f}, focus_spring},
        {MotionTrigger::Hover, {.scale = 1.05f}, hover_spring},
        {MotionTrigger::Press, {.scale = 0.9f}, press_spring}};
    HasMotionState st;
    auto t = resolve_motion(rules, {.hot = true, .active = true, .focus = true},
                            st);
    check(t[kScale].value == 0.9f && is_spring(t[kScale].mode, 0.22f),
          "press beats hover and focus for the same property");
    t = resolve_motion(rules, {.hot = true, .focus = true}, st);
    check(t[kScale].value == 1.05f && is_spring(t[kScale].mode, 0.11f),
          "releasing press recovers the still-active hover target");
    t = resolve_motion(rules, {.focus = true}, st);
    check(t[kScale].value == 1.02f && is_spring(t[kScale].mode, 0.33f),
          "leaving hover falls through to focus");
    t = resolve_motion(rules, {}, st);
    check(t[kScale].value == 1.f && is_spring(t[kScale].mode, 0.33f),
          "nothing active: rest, released along the last winning spring");
  }

  {
    std::vector<MotionRule> rules{{MotionTrigger::Appear,
                                   {.translate_x = {-40.f, 0.f},
                                    .opacity = {0.f, 1.f}},
                                   motion::Spring::gentle(),
                                   0.25f}};
    HasMotionState st;
    auto t = resolve_motion(rules, {}, st);
    check(t[kOpacity].set && t[kOpacity].reset_to == 0.f &&
              t[kOpacity].value == 1.f && t[kOpacity].delay == 0.25f,
          "first frame: appear resets to from, targets to, carries delay");
    check(t[kTx].reset_to == -40.f && t[kTx].value == 0.f,
          "appear works per property");
    t = resolve_motion(rules, {}, st);
    check(t[kOpacity].set && !t[kOpacity].reset_to.has_value() &&
              t[kOpacity].value == 1.f && t[kOpacity].delay == 0.f,
          "later frames: appear only pins the rest value");
  }

  {
    HasMotionState st;
    std::vector<MotionRule> open{
        {MotionTrigger::State, {.scale = {0.97f, 1.f}, .opacity = 1.f},
         motion::Spring::smooth()}};
    open[0].state = true;
    auto t = resolve_motion(open, {}, st);
    check(t[kScale].value == 1.f && t[kOpacity].value == 1.f,
          "state true targets to");
    open[0].state = false;
    t = resolve_motion(open, {}, st);
    check(t[kScale].value == 0.97f && t[kOpacity].value == 1.f,
          "state false targets from when given, else rest");
  }

  {
    HasMotionState st;
    std::vector<MotionRule> pop{
        {MotionTrigger::Change, {.scale = 1.2f}, motion::Spring::bouncy()}};
    pop[0].stamp = 1;
    auto t = resolve_motion(pop, {}, st);
    check(t[kScale].value == 1.f, "first sighting of a stamp does not fire");
    t = resolve_motion(pop, {}, st);
    check(t[kScale].value == 1.f, "same stamp does not fire");
    pop[0].stamp = 2;
    t = resolve_motion(pop, {}, st);
    check(t[kScale].value == 1.2f, "a new stamp fires the impulse");
    t = resolve_motion(pop, {}, st);
    check(t[kScale].value == 1.f, "the frame after, it springs back to rest");
  }

  {
    HasMotionState st;
    std::vector<MotionRule> rules{
        {MotionTrigger::Hover, {.scale = 1.05f}, hover_spring},
        {MotionTrigger::Change, {.scale = {1.3f, 1.f}}, motion::Spring::bouncy()}};
    rules[1].stamp = 1;
    resolve_motion(rules, {.hot = true}, st);
    rules[1].stamp = 2;
    auto t = resolve_motion(rules, {.hot = true}, st);
    check(t[kScale].reset_to == 1.3f && t[kScale].value == 1.f,
          "change with a from jumps there and settles to its to, over hover");
    t = resolve_motion(rules, {.hot = true}, st);
    check(t[kScale].value == 1.05f, "then hover's target is back in charge");
  }

  {
    HasMotionState st;
    std::vector<MotionRule> rules{
        {MotionTrigger::Change, {.scale = 1.2f}, motion::Spring::bouncy()},
        {MotionTrigger::Change, {.opacity = 0.5f}, motion::Spring::bouncy()}};
    rules[0].stamp = 1;
    rules[1].stamp = 7;
    resolve_motion(rules, {}, st);
    rules[0].stamp = 2;
    auto t = resolve_motion(rules, {}, st);
    check(t[kScale].value == 1.2f && t[kOpacity].value == 1.f,
          "each change rule keeps its own stamp, so only the changed one fires");
    rules[1].stamp = 8;
    t = resolve_motion(rules, {}, st);
    check(t[kScale].value == 1.f && t[kOpacity].value == 0.5f,
          "and the other fires on its own change");
  }

  {
    HasMotionState st;
    st.rest[static_cast<size_t>(MotionProperty::CornerRadius)] = 8.f;
    const ColorType red{255, 0, 0, 255}, blue{0, 0, 255, 255};
    std::vector<MotionRule> rules{
        {MotionTrigger::Hover, {.corner_radius = 40.f, .background = red},
         hover_spring}};
    auto t = resolve_motion(rules, {}, st);
    const size_t kRadius = static_cast<size_t>(MotionProperty::CornerRadius);
    check(t[kRadius].set && t[kRadius].value == 8.f,
          "corner radius rests at the value the caller supplied");
    check(t.background.mentioned && !t.background.set,
          "background at rest is flagged mentioned but unset, so the caller "
          "uses the configured colour");
    t = resolve_motion(rules, {.hot = true}, st);
    check(t[kRadius].value == 40.f && t.background.set &&
              t.background.value.r == 255 && t.background.value.b == 0,
          "hover targets the radius and colour");
    t = resolve_motion(rules, {}, st);
    check(!t.background.set && is_spring(t.background.mode, 0.11f),
          "hover off releases the colour along the hover spring");

    std::vector<MotionRule> state{
        {MotionTrigger::State, {.background = {blue, red}}, motion::Spring::smooth()}};
    state[0].state = false;
    t = resolve_motion(state, {}, st);
    check(t.background.set && t.background.value.b == 255,
          "state false with a from colour targets from");
    state[0].state = true;
    t = resolve_motion(state, {}, st);
    check(t.background.set && t.background.value.r == 255,
          "state true targets to");
  }

  {
    HasMotionState st;
    const ColorType red{255, 0, 0, 255}, blue{0, 0, 255, 255};
    std::vector<MotionRule> rules{{MotionTrigger::Appear, {.background = {red, blue}}, motion::Spring::smooth()}};
    auto t = resolve_motion(rules, {}, st);
    check(t.background.set && t.background.reset_to.has_value() && t.background.value.b == 255,
          "appear starts the background at from and targets to");
    t = resolve_motion(rules, {}, st);
    check(!t.background.set && t.background.rest.has_value() && t.background.rest->b == 255,
          "later frames keep appear's colour as the rest instead of the config colour");
  }

  check(kMotionProperties == 19 &&
            kMotionProperties == magic_enum::enum_count<MotionProperty>(),
        "kMotionProperties comes from magic_enum, no Count sentinel");

  {
    ui::imm::ComponentConfig cfg;
    cfg.with(on_hover({.scale = 1.05f})).with(on_press({.scale = 0.92f}));
    check(ui::imm::extensions_all<MotionExt>(cfg).size() == 2,
          "with() accumulates one extension per trigger block");
    check(ui::imm::extensions_of<MotionExt>(cfg) != nullptr &&
              motion_rules(cfg).size() == 2,
          "extensions_of finds the bridge rules ui used to own");
    check(ui::imm::extensions_of<int>(cfg) == nullptr,
          "extensions_of returns null for an absent type");
  }

  {
    HasMotionState st;
    std::vector<MotionRule> pop{{MotionTrigger::Change, {.scale = 0.97f}, motion::Spring::bouncy()}};
    pop[0].stamp = 1;
    resolve_motion(pop, {}, st);
    pop[0].stamp = 2;
    auto t = resolve_motion(pop, {}, st);
    check(t[kScale].value == 0.97f && t[kScale].pulse_rest.has_value() &&
              *t[kScale].pulse_rest == 1.f,
          "single-value change marks a pulse back to rest");
    t = resolve_motion(pop, {}, st);
    check(!t[kScale].pulse_rest.has_value() && t[kScale].value == 1.f,
          "frame after the pulse fires, rest is the target again");
  }

  {
    ui::imm::ComponentConfig cfg;
    cfg.with(afterhours::presets::fade_up());
    auto rules = motion_rules(cfg);
    check(rules.size() == 1 && rules[0].trigger == MotionTrigger::Appear,
          "with(presets::fade_up()) reaches motion_rules");
  }

  {
    struct FakeCtx {
      bool was_hot(afterhours::EntityID) { return false; }
      bool was_active(afterhours::EntityID) { return false; }
      bool has_focus(afterhours::EntityID) { return false; }
    } ctx;
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    const motion::Timeline tenth{.keys = {{0.f, 0.f}, {0.1f, 1.f}}, .curve = motion::curves::ease_out_quad};
    std::vector<MotionRule> rules;
    rules.push_back(on_change(1, {.scale = 0.5f}, tenth).rule);
    auto advance = [&](float dt) {
      e.get<motion::HasTracks>().advance(dt);
    };
    apply_motion(ctx, e, rules);
    rules[0].stamp = 2;
    apply_motion(ctx, e, rules);
    advance(0.05f);
    apply_motion(ctx, e, rules);
    float mid = apply_motion(ctx, e, rules).scale;
    check(mid < 0.99f && mid > 0.5f, "pulse is en route to its target");
    advance(0.05f);
    float peak = apply_motion(ctx, e, rules).scale;
    check(std::fabs(peak - 0.5f) < 0.05f, "pulse reaches its target value");
    advance(0.11f);
    float back = apply_motion(ctx, e, rules).scale;
    check(std::fabs(back - 1.f) < 0.05f, "pulse returns to rest afterwards");
    e.cleanup = true;
    EntityHelper::cleanup();
  }

  {
    struct FakeCtx {
      bool was_hot(afterhours::EntityID) { return false; }
      bool was_active(afterhours::EntityID) { return false; }
      bool has_focus(afterhours::EntityID) { return false; }
    } ctx;
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    const motion::Timeline slow{.keys = {{0.f, 0.f}, {1.f, 1.f}}, .curve = motion::curves::ease_out_quad};
    std::vector<MotionRule> rules;
    rules.push_back(on_change(1, {.scale = {1.3f, 1.f}}, slow).rule);
    apply_motion(ctx, e, rules);
    rules[0].stamp = 2;
    apply_motion(ctx, e, rules);
    e.get<motion::HasTracks>().advance(0.5f);
    float before = apply_motion(ctx, e, rules).scale;
    rules[0].stamp = 3;
    apply_motion(ctx, e, rules);
    float after = e.get<motion::HasTracks>().track<float>(kScale).value();
    check(std::fabs(after - before) < 1e-4f && std::fabs(after - 1.3f) > 0.05f,
          "with_reset re-fire mid-flight does not teleport to reset pose");
    e.cleanup = true;
    EntityHelper::cleanup();
  }

  {
    // Rules: per-property, release, delay, focus, essential (WMT 541-549,562)
    check(bridge_registered(),
          "including ui_motion registers the bridge; tracks do not freeze");
    auto pop = on_appear({.scale = {0.3f, 1.f}, .opacity = {0.f, 1.f}},
                         motion::Spring::bouncy());
    HasMotionState st;
    auto t = resolve_motion({pop.rule}, {}, st);
    check(std::get<motion::Spring>(t[kScale].mode).bounce > 0.f &&
              std::get<motion::Spring>(t[kOpacity].mode).bounce == 0.f &&
              std::get<motion::Spring>(t[kScale].mode).rest_delta == 0.001f,
          "pop_in springs scale, opacity does not overshoot, rest deltas wired");
    auto split = on_hover({.scale = 1.1f, .opacity = 0.5f}, motion::Spring::snappy());
    split.with_mode(MotionProperty::Opacity, motion::ease(0.2f, motion::linear()));
    HasMotionState st2;
    t = resolve_motion({split.rule}, {.hot = true}, st2);
    check(std::holds_alternative<motion::Spring>(t[kScale].mode) &&
              std::holds_alternative<motion::Timeline>(t[kOpacity].mode),
          "one property can carry its own mode");
    auto press = on_press({.scale = 0.9f}, motion::Spring{.response = 0.1f});
    press.with_release(motion::Spring{.response = 0.4f});
    HasMotionState st3;
    resolve_motion({press.rule}, {.active = true}, st3);
    t = resolve_motion({press.rule}, {}, st3);
    check(t[kScale].value == 1.f && is_spring(t[kScale].mode, 0.4f),
          "release goes back along its own spring, not the press one");
    auto delayed = on_hover({.scale = 1.1f}, motion::Spring::snappy(), 0.25f);
    HasMotionState st4;
    check(resolve_motion({delayed.rule}, {.hot = true}, st4)[kScale].delay == 0.25f,
          "delay is on every trigger builder, not just appear");
    auto state = on_state(false, {.scale = 1.2f}, motion::Spring{.response = 0.1f},
                          motion::Spring{.response = 0.5f});
    HasMotionState st5;
    check(is_spring(resolve_motion({state.rule}, {}, st5)[kScale].mode, 0.5f),
          "on_state(state, props, enter, exit) uses exit when off");
    auto focus = on_focus({.scale = 1.2f, .opacity = 0.8f});
    check(!focus.rule.props.scale.set && focus.rule.props.opacity.set,
          "on_focus drops transforms and keeps opacity/background");
    HasMotionState st6;
    std::vector<MotionRule> colour{{MotionTrigger::Hover,
        {.background = ColorType{255,0,0,255}}, motion::Spring::bouncy()}};
    t = resolve_motion(colour, {.hot = true}, st6);
    check(std::get<motion::Spring>(t.background.mode).bounce == 0.f,
          "colour tracks reject bouncy springs");
  }

  {
    struct FakeCtx {
      bool was_hot(afterhours::EntityID) { return false; }
      bool was_active(afterhours::EntityID) { return false; }
      bool has_focus(afterhours::EntityID) { return false; }
    } ctx;
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    std::vector<MotionRule> rules{on_appear(
        {.translate_y = {40.f, 0.f}, .opacity = {0.f, 1.f}},
        motion::ease(0.5f, motion::linear())).rule};
    motion::set_reduced(true);
    auto v = apply_motion(ctx, e, rules);
    check(v.translate_y == 0.f && v.opacity < 0.1f,
          "reduced: transform lands, opacity still fades");
    e.get<motion::HasTracks>().advance(0.075f);
    v = apply_motion(ctx, e, rules);
    check(v.opacity > 0.5f && v.opacity < 1.f,
          "reduced fade is about 150ms, not the authored 500ms");
    e.get<motion::HasTracks>().advance(0.1f);
    check(apply_motion(ctx, e, rules).opacity == 1.f, "reduced fade finishes");
    motion::set_reduced(false);

    // Essential runs under reduced; replay and appear keys re-enter.
    replay(e);
    rules[0].essential = true;
    motion::set_reduced(true);
    v = apply_motion(ctx, e, rules);
    check(v.translate_y > 30.f, "essential motion runs under reduced");
    motion::set_reduced(false);
    e.get<motion::HasTracks>().advance(1.f);
    check(apply_motion(ctx, e, rules).translate_y == 0.f, "essential landed");
    replay(e);
    check(apply_motion(ctx, e, rules).translate_y > 30.f,
          "replay() plays the entrance again");
    e.get<motion::HasTracks>().advance(1.f);
    rules[0] = on_appear_keyed(7, {.translate_y = {40.f, 0.f}},
                               motion::ease(0.5f, motion::linear())).rule;
    check(apply_motion(ctx, e, rules).translate_y > 30.f,
          "a new appear key is a new appearance");
    e.get<motion::HasTracks>().advance(1.f);
    e.addComponentIfMissing<ui::ShouldHide>();
    apply_motion(ctx, e, rules);
    e.removeComponentIfExists<ui::ShouldHide>();
    check(apply_motion(ctx, e, rules).translate_y > 30.f,
          "hiding resets appearance");
    e.cleanup = true;
    EntityHelper::cleanup();
  }

  {
    // Child stagger through the real hook: parent config, child indices.
    Entity &parent = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    parent.addComponent<ui::UIComponent>(parent.id);
    ui::imm::ComponentConfig pcfg;
    pcfg.with(with_child_stagger(0.1f));
    apply_motion_hook_inputs({}, parent, pcfg);
    check(parent.has<HasChildStagger>(), "container carries the stagger");
    std::vector<Entity *> kids;
    for (int i = 0; i < 3; ++i) {
      Entity &k = EntityHelper::createEntity();
      EntityHelper::merge_entity_arrays();
      k.addComponent<ui::UIComponent>(k.id).set_parent(parent.id);
      parent.get<ui::UIComponent>().add_child(k.id);
      ui::imm::ComponentConfig cfg;
      cfg.with(on_appear({.opacity = {0.f, 1.f}},
                         motion::ease(0.1f, motion::linear())));
      apply_motion_hook_inputs({}, k, cfg);
      kids.push_back(&k);
    }
    for (auto *k : kids) k->get<motion::HasTracks>().advance(0.15f);
    auto op = [](Entity *k) {
      return k->get<motion::HasTracks>().track<float>(kOpacity).value();
    };
    check(op(kids[0]) == 1.f && op(kids[1]) > 0.f && op(kids[1]) < 1.f &&
              op(kids[2]) == 0.f,
          "with_child_stagger delays children by index");
    for (auto *k : kids) k->cleanup = true;
    parent.cleanup = true;
    EntityHelper::cleanup();
  }

  {
    struct FakeCtx {
      bool was_hot(afterhours::EntityID) { return false; }
      bool was_active(afterhours::EntityID) { return false; }
      bool has_focus(afterhours::EntityID) { return false; }
    } ctx;
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    // initial pose, then a state rule moves it; text/border colours fade.
    std::vector<MotionRule> rules{
        initial({.opacity = 0.f}).rule,
        on_state(true, {.opacity = 1.f,
                        .text = ColorType{255, 255, 255, 255},
                        .border = ColorType{0, 0, 255, 255}},
                 motion::ease(0.2f, motion::linear())).rule};
    MotionRests rests;
    rests.text = {0, 0, 0, 255};
    rests.border = {255, 0, 0, 255};
    auto v = apply_motion(ctx, e, rules, rests);
    check(v.opacity == 0.f, "initial() is the pose before anything drives it");
    e.get<motion::HasTracks>().advance(0.1f);
    v = apply_motion(ctx, e, rules, rests);
    check(v.opacity > 0.4f && v.text.has_value() && v.text->r > 60 &&
              v.border.has_value() && v.border->b > 40,
          "text and border colours are motion properties, not just background");
    e.cleanup = true;
    EntityHelper::cleanup();

    Entity &l = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    std::vector<MotionRule> spin{afterhours::presets::spin_rule(1.f)};
    apply_motion(ctx, l, spin);
    l.get<motion::HasTracks>().advance(0.25f);
    check(std::fabs(apply_motion(ctx, l, spin).rotation - 90.f) < 1.f,
          "loop() cycles");
    l.get<motion::HasTracks>().advance(1.f);
    check(std::fabs(apply_motion(ctx, l, spin).rotation - 90.f) < 1.f &&
              l.get<motion::HasTracks>().any_active(),
          "and keeps cycling");
    l.cleanup = true;
    EntityHelper::cleanup();

    check(origin_for(ui::overlay::Placement::Below).y == 0.f &&
              origin_for(ui::overlay::Placement::Above).y == 1.f &&
              origin_for(ui::overlay::Placed{0, 0, ui::overlay::Placement::Right, true}).x == 0.f,
          "origin_for grows an overlay from the edge touching its anchor");
    auto down = afterhours::presets::slide_in(afterhours::presets::Direction::Down,
                                              ui::h720(24.f));
    check(down.props.translate_y.from_size.has_value() &&
              !down.props.translate_x.set,
          "slide_in takes a direction and design units");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}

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

  check(kMotionProperties == 7 &&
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
    struct FakeCtx {
      bool hot = true;
      bool was_hot(afterhours::EntityID) { return hot; }
      bool was_active(afterhours::EntityID) { return false; }
      bool has_focus(afterhours::EntityID) { return false; }
    } ctx;
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    const motion::Timeline tenth{.keys = {{0.f, 0.f}, {0.1f, 1.f}}};
    std::vector<MotionRule> rules{
        {MotionTrigger::Hover, {.scale = 1.5f, .blur = 8.f}, tenth}};
    apply_motion(ctx, e, rules);
    e.get<motion::HasTracks>().advance(0.1f);
    check(std::fabs(apply_motion(ctx, e, rules).scale - 1.5f) < 1e-4f,
          "hover scale arrives before the rule is removed");
    rules = {{MotionTrigger::Hover, {.opacity = 0.5f}, tenth}};
    const MotionValues mv = apply_motion(ctx, e, rules);
    check(mv.scale == 1.f && !mv.blur.has_value(),
          "properties no rule mentions stop applying their stale tracks");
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
    const motion::Timeline tenth{.keys = {{0.f, 0.f}, {0.1f, 1.f}}};
    const MotionRests rests{.background = ColorType{255, 0, 0, 255}};
    std::vector<MotionRule> rules;
    rules.push_back(
        on_change(1, {.background = ColorType{0, 0, 255, 255}}, tenth).rule);
    apply_motion(ctx, e, rules, rests);
    rules[0].stamp = 2;
    apply_motion(ctx, e, rules, rests);
    e.get<motion::HasTracks>().advance(0.05f);
    apply_motion(ctx, e, rules, rests);
    e.get<motion::HasTracks>().advance(0.05f);
    const auto peak = apply_motion(ctx, e, rules, rests).background;
    check(peak && peak->b > 250 && peak->r < 5,
          "a background pulse reaches its colour without an appear rest");
    e.get<motion::HasTracks>().advance(0.1f);
    const auto back = apply_motion(ctx, e, rules, rests).background;
    check(back && back->r > 250 && back->b < 5,
          "the background pulse then returns to the configured colour");
    e.cleanup = true;
    EntityHelper::cleanup();
  }

  {
    Entity &e = EntityHelper::createEntity();
    EntityHelper::merge_entity_arrays();
    e.addComponent<HasColor>(ColorType{255, 0, 0, 255});
    e.addComponent<ui::HasBlur>().radius = 2.f;
    auto &st = e.addComponentIfMissing<HasMotionState>();
    st.has_exit = true;
    st.exit_props = {.corner_radius = 20.f,
                     .blur = 8.f,
                     .background = ColorType{0, 0, 255, 255}};
    st.exit_mode = motion::Timeline{.keys = {{0.f, 0.f}, {0.1f, 1.f}}};
    check(exit_retention(e), "an exit with only blur, radius and colour is retained");
    e.get<motion::HasTracks>().advance(0.05f);
    apply_exit_frame(e);
    check(e.has<ui::HasBlur>() && std::fabs(e.get<ui::HasBlur>().radius - 5.f) < 1e-4f,
          "the exit frame applies the blur track from the configured radius");
    check(e.has<ui::HasRoundedCorners>() &&
              e.get<ui::HasRoundedCorners>().radius_px.has_value() &&
              std::fabs(*e.get<ui::HasRoundedCorners>().radius_px - 10.f) < 1e-4f,
          "the exit frame applies the corner-radius track");
    const ColorType mid = e.get<HasColor>().color();
    check(mid.a == 255 && mid.r > 40 && mid.b > 40,
          "an exit background starts from the widget colour, not transparent black");
    e.cleanup = true;
    EntityHelper::cleanup();
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}

// Pointer and wheel input resolved against the last full frame's layout, with
// the build count as the evidence: a callback where nothing changed rebuilds
// nothing, and a click is delivered exactly once by the frame that follows.

#define FMT_HEADER_ONLY
#include <fmt/format.h>
#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui.h>
#include <afterhours/ah.h>

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static std::size_t allocs = 0;
static bool counting = false;
void *operator new(std::size_t n) {
  if (counting)
    allocs++;
  return std::malloc(n);
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

static int builds = 0;
static int clicks = 0;
static int presses_seen = 0;
static EntityID button_id = -1;
static EntityID scroll_id = -1;

struct BuildUI : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    builds++;
    if (ctx.mouse.just_pressed)
      presses_seen++;
    auto [left, right] = hsplit(ctx, mk(entity), {pixels(200), expand(1.f)});
    auto b = button(ctx, mk(left.ent(), 0), "Click Me");
    button_id = b.id();
    if (b)
      clicks++;
    auto view = div(ctx, mk(right.ent(), 0),
                    ComponentConfig{}
                        .with_size({pixels(300), pixels(200)})
                        .with_overflow(Overflow::Scroll, Axis::Y));
    scroll_id = view.id();
    div(ctx, mk(view.ent(), 0),
        ComponentConfig{}.with_size({pixels(300), pixels(1000)}));
  }
};

static RectangleType rect_of(EntityID id) {
  return UICollectionHolder::getEntityForIDEnforce(id)
      .get<UIComponent>()
      .rect();
}
static std::size_t entity_count() {
  return UICollectionHolder::get().collection.get_entities().size();
}

int main() {
  printf("=== retained input pass ===\n\n");
  testing::test_input::detail::test_mode = true;
  testing::test_input::reset_all();
  testing::test_input::set_mouse_position(10.f, 550.f);

  input::add_singleton_components(EntityHelper::createEntity(),
                                  ui::default_keymap<DefaultAction>());
  SystemManager systems;
  input::register_update_systems(systems);
  ui::setup_with_resolution<>(systems, {800, 600},
                              std::make_unique<BuildUI>());
  RetainedInputPass<> retained;

  check(retained.run(0.016f).needs_full_frame,
        "no tree yet, so a full frame is owed");
  systems.run(0.016f);
  check(builds == 1 && retained.available(),
        "a full frame publishes a retained tree");
  const auto generation = retained.run(0.f).tree_generation;

  // A mouse crossing empty space.
  testing::test_input::reset_frame();
  const std::size_t entities = entity_count();
  const auto button_rect = rect_of(button_id);
  testing::test_input::set_mouse_position(14.f, 550.f);
  auto result = retained.run(0.016f);
  check(result.ran && !result.needs_full_frame,
        "a move that changed nothing owes no frame");
  check(builds == 1 && entity_count() == entities &&
            rect_of(button_id).width == button_rect.width,
        "and rebuilt, retired and cleaned up nothing");
  check(result.tree_generation == generation,
        "the tree is the same generation");

  // Hovering the button changes what is drawn.
  testing::test_input::reset_frame();
  testing::test_input::set_mouse_position(
      button_rect.x + button_rect.width / 2.f,
      button_rect.y + button_rect.height / 2.f);
  result = retained.run(0.016f);
  check(result.ran && result.needs_full_frame && result.hot_id == button_id,
        "a hover that landed on a widget owes a frame");
  check(retained.run(0.016f).needs_full_frame && !retained.available(),
        "and a second pass is refused until that frame runs");
  systems.run(result.dt);
  check(builds == 2, "which rebuilds once");

  // Moving inside it does not.
  testing::test_input::reset_frame();
  testing::test_input::set_mouse_position(
      button_rect.x + button_rect.width / 2.f + 3.f,
      button_rect.y + button_rect.height / 2.f);
  result = retained.run(0.016f);
  check(result.ran && !result.needs_full_frame && builds == 2,
        "a move inside the same widget owes nothing");

  // A click, resolved in the callback it arrived in and delivered once.
  testing::test_input::reset_frame();
  testing::test_input::simulate_click(
      button_rect.x + button_rect.width / 2.f,
      button_rect.y + button_rect.height / 2.f);
  result = retained.run(0.016f);
  check(result.needs_full_frame && clicks == 0,
        "the click is resolved but not yet delivered to emit");
  systems.run(result.dt);
  check(clicks == 1, "the full frame delivers it exactly once");
  check(presses_seen == 1,
        "and emit still sees the press edge the pass consumed");
  testing::test_input::simulate_mouse_release();
  result = retained.run(0.016f);
  if (result.needs_full_frame)
    systems.run(result.dt);
  check(clicks == 1, "the release does not click again");

  // The wheel, applied once though the backend still has it pending when the
  // full frame runs.
  testing::test_input::reset_frame();
  const auto scroll_rect = rect_of(scroll_id);
  testing::test_input::set_mouse_position(scroll_rect.x + 50.f,
                                          scroll_rect.y + 50.f);
  result = retained.run(0.016f);
  if (result.needs_full_frame)
    systems.run(result.dt);
  testing::test_input::reset_frame();
  testing::input_injector::set_mouse_wheel(0.f, -1.f);
  result = retained.run(0.016f);
  auto &scroll = UICollectionHolder::getEntityForIDEnforce(scroll_id)
                     .get<HasScrollView>();
  const float target = scroll.scroll_target.y;
  printf("  scroll target after one notch: %.1f\n", target);
  check(result.needs_full_frame && target > 0.f,
        "a wheel notch moves the retained scroll view");
  systems.run(result.dt);
  check(UICollectionHolder::getEntityForIDEnforce(scroll_id)
                .get<HasScrollView>()
                .scroll_target.y == target,
        "and the full frame does not apply the same delta again");

  // Input only a full frame may take, declined before the mouse is touched.
  testing::test_input::reset_frame();
  testing::test_input::push_key(keys::TAB);
  result = retained.run(0.016f);
  check(!result.ran && result.needs_full_frame,
        "a key owes a full frame rather than tabbing twice");
  systems.run(result.dt);
  testing::test_input::reset_all();
  testing::test_input::set_mouse_position(10.f, 550.f);
  window_events::push({window_events::Type::Resized, 900, 600, 2.f});
  result = retained.run(0.016f);
  check(!result.ran && result.needs_full_frame,
        "a window event owes layout");
  window_events::take();
  systems.run(result.dt);

  // Counted, not timed: allocations are deterministic on a shared machine
  // and a millisecond is not.
  testing::test_input::reset_frame();
  testing::test_input::set_mouse_position(12.f, 550.f);
  allocs = 0;
  counting = true;
  result = retained.run(0.016f);
  counting = false;
  const std::size_t retained_allocs = allocs;
  allocs = 0;
  counting = true;
  systems.run(0.016f);
  counting = false;
  printf("  retained pass %zu allocations, full frame %zu\n", retained_allocs,
         allocs);
  check(!result.needs_full_frame && retained_allocs < allocs,
        "resolving a move costs less than rebuilding the tree");

  retained.invalidate();
  check(!retained.available() && retained.run(0.016f).needs_full_frame,
        "an invalidated tree is not hit-tested");

  testing::test_input::reset_all();
  testing::test_input::detail::test_mode = false;
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

// The untouched ui::setup bridge: lifecycle dispatch must be wired after
// every input system, and a draggable-children reorder must report through
// the same handlers as a drag listener. Separate process because setup()
// creates permanent singletons.

#define FMT_HEADER_ONLY
#include <fmt/format.h>
#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui.h>
#include <afterhours/ah.h>

#include <algorithm>
#include <cstdio>
#include <format>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

static std::vector<std::string> g_events;
static EntityID g_button = -1;
static std::vector<EntityID> g_rows;

struct BuildUI : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    auto play = button(ctx, mk(entity, 0),
                       ComponentConfig{}
                           .with_size(ComponentSize{pixels(120), pixels(40)})
                           .with_absolute_position(0.f, 0.f)
                           .with_label("Play")
                           .with_debug_name("play"));
    g_button = play.id();
    auto group = div(ctx, mk(entity, 1),
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(200), pixels(200)})
                         .with_absolute_position(0.f, 100.f)
                         .with_flex_direction(FlexDirection::Column)
                         .with_draggable_children()
                         .with_debug_name("group"));
    g_rows.clear();
    for (int i = 0; i < 4; i++)
      g_rows.push_back(
          div(ctx, mk(group.ent(), i),
              ComponentConfig{}
                  .with_size(ComponentSize{pixels(200), pixels(50)})
                  .with_debug_name(std::format("row{}", i)))
              .id());
  }
};

static bool has(const std::string &want, bool quiet = false) {
  if (std::find(g_events.begin(), g_events.end(), want) != g_events.end())
    return true;
  if (quiet)
    return false;
  fprintf(stderr, "        missing %s in [", want.c_str());
  for (const auto &e : g_events)
    fprintf(stderr, "%s ", e.c_str());
  fprintf(stderr, "]\n");
  return false;
}

static std::pair<float, float> centre(EntityID id) {
  const auto rect =
      UICollectionHolder::getEntityForIDEnforce(id).get<UIComponent>().rect();
  return {rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f};
}

int main() {
  printf("=== UI lifecycle through ui::setup ===\n\n");
  testing::test_input::detail::test_mode = true;
  testing::test_input::reset_all();

  SystemManager systems;
  Entity &root = ui::setup_with_resolution<>(systems, {800, 600},
                                             std::make_unique<BuildUI>());
  auto &ctx = root.get<DefaultUIContext>();
  auto record = [](Entity &e, const UIEvent &event) {
    g_events.push_back(std::string(magic_enum::enum_name(event.kind)) + ":" +
                       e.get<UIComponentDebug>().name());
  };
  ctx.add_lifecycle(on_hover(record), on_unhover(record), on_focus(record),
                    on_blur(record), on_press(record), on_release(record),
                    on_drag_start(record), on_drag(record),
                    on_drag_end(record), on_click(record));

  auto frame = [&](float x, float y) {
    g_events.clear();
    testing::test_input::set_mouse_position(x, y);
    systems.run(1.f / 60.f);
  };

  frame(600.f, 500.f);
  CHECK(g_button != -1);
  CHECK(g_rows.size() == 4);
  // Tabbing grabbed the only tab stop; that is a focus edge, source Grab.
  CHECK(has("Focus:play"));

  const auto [bx, by] = centre(g_button);
  frame(bx, by);
  CHECK(has("Hover:play"));
  testing::test_input::simulate_mouse_press();
  frame(bx, by);
  CHECK(has("Press:play"));
  CHECK(has("Click:play"));
  testing::test_input::simulate_mouse_release();
  frame(bx, by);
  CHECK(has("Release:play"));

  const auto [rx, ry] = centre(g_rows[0]);
  frame(rx, ry);
  testing::test_input::simulate_mouse_press();
  frame(rx, ry);
  CHECK(!has("DragStart:row0", true));
  frame(rx, ry + 115.f);
  CHECK(has("DragStart:row0"));
  CHECK(has("Drag:row0"));
  frame(rx, ry + 125.f);
  CHECK(has("Drag:row0"));
  CHECK(!has("DragStart:row0", true));
  testing::test_input::simulate_mouse_release();
  frame(rx, ry + 125.f);
  CHECK(has("DragEnd:row0"));

  auto *state = EntityHelper::get_singleton_cmp<DragGroupState>();
  CHECK(state != nullptr);
  if (state)
    CHECK(state->events.size() == 1);

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

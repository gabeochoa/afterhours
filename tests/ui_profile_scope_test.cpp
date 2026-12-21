// The UI bridges' children, profiled nested under the bridge that ran them.
// Coverage, not speed: layout and clicks have names, phases and entity counts
// instead of being one aggregate remainder.

#define AFTERHOURS_ENABLE_PROFILING 1
#define FMT_HEADER_ONLY
#include <fmt/format.h>
#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui.h>
#include <afterhours/ah.h>

#include <cstdio>
#include <string>
#include <vector>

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

struct Record {
  std::string name;
  SystemPhase phase;
  bool begin;
  int depth;
  int entities;
};
static std::vector<Record> records;
static int depth_now = 0;

struct BuildUI : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    auto [left, right] = hsplit(ctx, mk(entity), {pixels(200), expand(1.f)});
    button(ctx, mk(left.ent(), 0), "Click Me");
    button(ctx, mk(right.ent(), 0), "And Me");
  }
};

static const Record *find(const std::string &needle, bool begin) {
  for (const auto &r : records)
    if (r.begin == begin && r.name.find(needle) != std::string::npos)
      return &r;
  return nullptr;
}

int main() {
  printf("=== ui profile scopes ===\n\n");
  SystemManager::set_profile_hook(SystemProfileHook{
      [](std::string_view n, SystemPhase p) {
        records.push_back({std::string(n), p, true, ++depth_now, 0});
      },
      [](std::string_view n, SystemPhase p, int entities) {
        records.push_back({std::string(n), p, false, depth_now--, entities});
      }});

  SystemManager systems;
  ui::setup_with_resolution<>(systems, {800, 600},
                              std::make_unique<BuildUI>());
  systems.run(0.016f);

  printf("  %zu bracket events\n", records.size());
  for (const char *child : {"ClearUIComponentChildren", "RunAutoLayout",
                            "ResolveHitTarget", "HandleClicks",
                            "HandleScrollInput", "EndUIContextManager"}) {
    const Record *begin = find(child, true);
    check(begin && begin->depth == 2 &&
              begin->phase == SystemPhase::Update,
          std::string(child) + " is timed nested under its bridge");
  }
  const Record *bridge = find("UIPluginPostUpdateBridge", true);
  check(bridge && bridge->depth == 1, "and the bridge is still there");
  const Record *layout = find("RunAutoLayout", false);
  const Record *clear = find("ClearUIComponentChildren", false);
  check(clear && clear->entities > 0,
        "a bridge child reports the entities it visited");
  check(layout != nullptr, "layout ends as well as begins");
  check(depth_now == 0, "every bracket is matched");

  // Order, not only presence: the child has to be inside the bridge's bracket.
  int bridge_at = -1, child_at = -1, bridge_end = -1;
  for (int i = 0; i < static_cast<int>(records.size()); i++) {
    if (records[i].name.find("UIPluginPostUpdateBridge") !=
        std::string::npos)
      (records[i].begin ? bridge_at : bridge_end) = i;
    if (records[i].begin &&
        records[i].name.find("HandleClicks") != std::string::npos)
      child_at = i;
  }
  check(bridge_at >= 0 && child_at > bridge_at && bridge_end > child_at,
        "clicks run inside the post-update bridge's bracket");

  // Render phase and crash-name restoration, with a list of our own.
  struct Marker : System<UIComponent> {
    std::string_view name() const override { return "marker-child"; }
    bool checked = false;
    void for_each_with(Entity &, UIComponent &, float) override {
      if (checked)
        return;
      checked = true;
      check(std::string(crash::running_system()) == "marker-child",
            "a crash inside a bridge child names the child");
    }
  };
  struct Outer : System<> {
    std::string_view name() const override { return "outer"; }
    bool should_iterate() const override { return false; }
  };
  records.clear();
  {
    Outer outer;
    SystemProfileScope scope(&outer, SystemPhase::Render);
    std::vector<std::unique_ptr<SystemBase>> children;
    children.push_back(std::make_unique<Marker>());
    run_systems_on_ui_entities(children, 0.016f, /*is_render=*/true);
    check(std::string(crash::running_system()) == "outer",
          "and the bridge is running again afterwards, not nothing");
  }
  check(crash::running_system() == nullptr, "with nothing left over");
  const Record *marker = find("marker-child", true);
  check(marker && marker->phase == SystemPhase::Render && marker->depth == 2,
        "a render child is timed in the render phase");

  // A disabled group tells its systems they stopped.
  struct Grouped : System<> {
    int deactivated = 0;
    bool should_iterate() const override { return false; }
    void on_deactivate(float) override { deactivated++; }
  };
  SystemManager grouped_manager;
  auto grouped = std::make_unique<Grouped>();
  Grouped *grouped_ptr = grouped.get();
  grouped_manager.register_update_system(std::move(grouped), "later");
  Entities entities;
  grouped_manager.tick(entities, 0.016f);
  grouped_manager.set_group_enabled("later", false);
  grouped_manager.tick(entities, 0.016f);
  grouped_manager.tick(entities, 0.016f);
  check(grouped_ptr->deactivated == 1,
        "disabling a group deactivates its systems once");

  SystemManager::set_profile_hook(SystemProfileHook{});
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

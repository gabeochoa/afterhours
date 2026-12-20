// setup, run, and the after-UI render registration erase their user-system
// packs into vector<unique_ptr<SystemBase>> before any real work. The thing
// that can break quietly is order: UI systems misordered by hand still run
// and never lay out. So this checks identity and position in the manager's
// lists, the order the systems actually tick in, and a laid-out widget, plus
// the empty-pack and default-resolution spellings in a child process (setup
// makes permanent singletons, so it gets one call per process).

#ifndef AFTER_HOURS_USE_NONE
#define AFTER_HOURS_USE_NONE 1
#endif
#define FMT_HEADER_ONLY
#include <fmt/format.h>
#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui.h>
#include <afterhours/ah.h>

#include <cstdio>
#include <memory>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace afterhours;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

static std::vector<int> ticked;

template <int N> struct Marker : System<> {
  bool should_iterate() const override { return false; }
  void once(float) override { ticked.push_back(N); }
};

static EntityID button_id = -1;

struct BuildUI : System<ui::DefaultUIContext> {
  void for_each_with(Entity &entity, ui::DefaultUIContext &ctx, float) override {
    ticked.push_back(0);
    auto b = ui::imm::button(ctx, ui::imm::mk(entity), "Click Me");
    button_id = b.id();
  }
};

static bool is_default_setup() {
  SystemManager systems;
  Entity &root = ui::setup<>(systems);
  const auto *rez =
      EntityHelper::get_singleton_cmp<window_manager::ProvidesCurrentResolution>();
  return root.has<ui::UIComponent>() && systems.update_systems_.size() == 3 &&
         rez && rez->width() == 1280 && rez->height() == 720;
}

int main() {
  const pid_t pid = fork();
  if (pid == 0)
    _exit(is_default_setup() ? 0 : 1);
  int status = 0;
  waitpid(pid, &status, 0);
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);

  if (!EntityHelper::has_singleton<input::InputCollector>())
    input::add_singleton_components(EntityHelper::createEntity(),
                                    ui::default_keymap<ui::DefaultAction>());

  auto first = std::make_unique<Marker<1>>();
  std::unique_ptr<SystemBase> second = std::make_unique<Marker<2>>();
  auto build = std::make_unique<BuildUI>();
  auto third = std::make_unique<Marker<3>>();
  SystemBase *expected[] = {first.get(), second.get(), build.get(),
                            third.get()};

  SystemManager systems;
  Entity &root = ui::setup_with_resolution<>(
      systems, {800, 600}, std::move(first), std::move(second),
      std::move(build), std::move(third));

  CHECK(root.has<ui::UIComponent>());
  // Before bridge, the caller's four in argument order, after bridge,
  // tooltips.
  CHECK(systems.update_systems_.size() == 7);
  if (systems.update_systems_.size() == 7) {
    CHECK(dynamic_cast<ui::UIPluginPreUpdateBridge<ui::DefaultAction> *>(
              systems.update_systems_[0].get()) != nullptr);
    for (int i = 0; i < 4; i++)
      CHECK(systems.update_systems_[1 + i].get() == expected[i]);
    CHECK(dynamic_cast<ui::UIPluginPostUpdateBridge<ui::DefaultAction> *>(
              systems.update_systems_[5].get()) != nullptr);
    CHECK(dynamic_cast<ui::UpdateTooltips<ui::DefaultAction> *>(
              systems.update_systems_[6].get()) != nullptr);
  }

  auto over_one = std::make_unique<Marker<4>>();
  auto over_two = std::make_unique<Marker<5>>();
  SystemBase *over[] = {over_one.get(), over_two.get()};
  ui::register_render_systems_after_ui<ui::DefaultAction>(
      systems, ui::DefaultAction::None, std::move(over_one),
      std::move(over_two));
  CHECK(systems.render_systems_.size() == 4);
  if (systems.render_systems_.size() == 4) {
    CHECK(systems.render_systems_[2].get() == over[0]);
    CHECK(systems.render_systems_[3].get() == over[1]);
  }

  systems.run(1.f / 60.f);

  // Update markers around the build, then the render markers. Render systems
  // tick in both the mutable and const passes, and Marker only overrides the
  // mutable once, so each appears once here.
  CHECK((ticked == std::vector<int>{1, 2, 0, 3, 4, 5}));
  CHECK(button_id != -1);
  if (button_id != -1) {
    const auto rect = ui::UICollectionHolder::getEntityForIDEnforce(button_id)
                          .get<ui::UIComponent>()
                          .rect();
    CHECK(rect.width > 0.f);
    CHECK(rect.height > 0.f);
  }

  std::printf("setup_pack_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}

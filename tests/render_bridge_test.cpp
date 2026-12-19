// The render bridge picks its renderer as a template argument, so a TU that
// only registers one renderer does not instantiate the other. This test
// deliberately registers both, which is the runtime-choice shape an app can
// still write, and checks that each registration keeps its renderer, its
// debug overlay, and its place in the render list. The symbol side of the
// claim (hello carries no RenderBatched) is a compile probe, not something a
// running test can see about itself.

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

struct Marker : System<> {
  bool should_iterate() const override { return false; }
};

template <bool Batched>
static void check_bridge(SystemManager &systems, ui::DefaultAction toggle) {
  CHECK(systems.render_systems_.size() == 3);

  auto *bridge = dynamic_cast<ui::UIPluginRenderBridge<ui::DefaultAction, Batched> *>(
      systems.render_systems_[0].get());
  CHECK(bridge != nullptr);
  CHECK(dynamic_cast<ui::UIPluginRenderBridge<ui::DefaultAction, !Batched> *>(
            systems.render_systems_[0].get()) == nullptr);
  if (!bridge)
    return;

  CHECK(!bridge->should_iterate());
  CHECK(bridge->systems.size() == 2);
  if (bridge->systems.size() != 2)
    return;

  if constexpr (Batched) {
    CHECK(dynamic_cast<ui::RenderBatched<ui::DefaultAction> *>(
              bridge->systems[0].get()) != nullptr);
    CHECK(dynamic_cast<ui::RenderImm<ui::DefaultAction> *>(
              bridge->systems[0].get()) == nullptr);
  } else {
    CHECK(dynamic_cast<ui::RenderImm<ui::DefaultAction> *>(
              bridge->systems[0].get()) != nullptr);
    CHECK(dynamic_cast<ui::RenderBatched<ui::DefaultAction> *>(
              bridge->systems[0].get()) == nullptr);
  }

  auto *debug = dynamic_cast<ui::RenderDebugAutoLayoutRoots<ui::DefaultAction> *>(
      bridge->systems[1].get());
  CHECK(debug != nullptr);
  CHECK(debug && debug->toggle_action == toggle);

  // Tooltip still paints after the UI, and the caller's system after that.
  CHECK(dynamic_cast<ui::RenderTooltip<ui::DefaultAction> *>(
            systems.render_systems_[1].get()) != nullptr);
  CHECK(dynamic_cast<Marker *>(systems.render_systems_[2].get()) != nullptr);
}

int main() {
  {
    SystemManager systems;
    ui::register_render_systems_after_ui<ui::DefaultAction>(
        systems, ui::DefaultAction::WidgetPress, std::make_unique<Marker>());
    check_bridge<false>(systems, ui::DefaultAction::WidgetPress);
  }

  {
    SystemManager systems;
    ui::register_batched_render_systems_after_ui<ui::DefaultAction>(
        systems, ui::DefaultAction::MenuBack, std::make_unique<Marker>());
    check_bridge<true>(systems, ui::DefaultAction::MenuBack);
  }

  // The default toggle still works on both spellings.
  {
    SystemManager immediate;
    ui::register_render_systems<ui::DefaultAction>(immediate);
    CHECK(immediate.render_systems_.size() == 2);

    SystemManager batched;
    ui::register_batched_render_systems<ui::DefaultAction>(batched);
    CHECK(batched.render_systems_.size() == 2);
  }

  std::printf("render_bridge_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}

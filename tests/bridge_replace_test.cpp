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

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

static int g_pre_runs = 0, g_layout_runs = 0, g_scroll_runs = 0,
           g_render_runs = 0;
struct ReplacementPre : System<> {
  void once(float) override { g_pre_runs++; }
  void for_each_with(Entity &, float) override {}
};
struct ReplacementLayout : System<> {
  void once(float) override { g_layout_runs++; }
  void for_each_with(Entity &, float) override {}
};
struct ReplacementScroll : System<> {
  void once(float) override { g_scroll_runs++; }
  void for_each_with(Entity &, float) override {}
};
struct ReplacementRender : System<> {
  void once(float) override { g_render_runs++; }
  void for_each_with(Entity &, float) override {}
};
struct NeverRegistered : System<> {
  void for_each_with(Entity &, float) override {}
};
struct SubScroll : HandleScrollInput<DefaultAction> {};

using Systems = std::vector<std::unique_ptr<SystemBase>>;

static std::vector<std::string> names_of(const Systems &systems) {
  std::vector<std::string> out;
  for (auto &s : systems) out.emplace_back(s->name());
  return out;
}

template <typename Old>
static bool is_exact(const SystemBase *system) {
  return system && typeid(*system) == typeid(Old);
}

template <typename Old>
static size_t index_of_exact(const Systems &systems) {
  for (size_t i = 0; i < systems.size(); i++)
    if (is_exact<Old>(systems[i].get())) return i;
  return systems.size();
}

template <typename Old>
static size_t count_exact(const Systems &systems) {
  size_t n = 0;
  for (auto &s : systems)
    if (is_exact<Old>(s.get())) n++;
  return n;
}

template <typename Bridge>
static std::vector<Bridge *> find_bridges(Systems &registered) {
  std::vector<Bridge *> out;
  for (auto &s : registered)
    if (auto *b = dynamic_cast<Bridge *>(s.get())) out.push_back(b);
  return out;
}

// Only slot `idx` changed, to a system whose name contains `needle`.
static bool only_slot_changed(const std::vector<std::string> &before,
                              const std::vector<std::string> &after,
                              size_t idx, const char *needle) {
  if (before.size() != after.size() || idx >= after.size()) return false;
  if (after[idx].find(needle) == std::string::npos) return false;
  for (size_t i = 0; i < after.size(); i++)
    if (i != idx && after[i] != before[i]) return false;
  return true;
}

int main() {
  printf("=== bridge system replace ===\n\n");

  // --- Combined post-update bridge -------------------------------------
  {
    UIPluginPostUpdateBridge<DefaultAction> stock;
    const auto default_names = names_of(stock.systems);
    const size_t scroll_idx =
        index_of_exact<HandleScrollInput<DefaultAction>>(stock.systems);
    CHECK(scroll_idx < stock.systems.size());

    // False path: no bridge registered at all.
    SystemManager sm_empty;
    CHECK((!replace_post_update_system<DefaultAction,
                                       HandleScrollInput<DefaultAction>>(
        sm_empty, std::make_unique<ReplacementScroll>())));

    SystemManager sm;
    register_after_ui_updates<DefaultAction>(sm);
    auto bridges = find_bridges<UIPluginPostUpdateBridge<DefaultAction>>(
        sm.update_systems_);
    CHECK(bridges.size() == 1);
    if (bridges.size() != 1) return 1;
    auto *bridge = bridges[0];
    CHECK(names_of(bridge->systems) == default_names);

    // False path: bridge present, target absent.
    CHECK((!replace_post_update_system<DefaultAction, NeverRegistered>(
        sm, std::make_unique<ReplacementScroll>())));
    CHECK(names_of(bridge->systems) == default_names);

    // False path: null replacement.
    CHECK((!replace_post_update_system<DefaultAction,
                                       HandleScrollInput<DefaultAction>>(
        sm, std::unique_ptr<ReplacementScroll>{})));
    CHECK(names_of(bridge->systems) == default_names);

    CHECK((replace_post_update_system<DefaultAction,
                                      HandleScrollInput<DefaultAction>>(
        sm, std::make_unique<ReplacementScroll>())));
    CHECK(only_slot_changed(default_names, names_of(bridge->systems),
                            scroll_idx, "ReplacementScroll"));
    CHECK(count_exact<HandleScrollInput<DefaultAction>>(bridge->systems) ==
          0);
    bridge->systems[scroll_idx]->once(0.f);
    CHECK(g_scroll_runs == 1);

    // False path: target already replaced, so it is now absent.
    CHECK((!replace_post_update_system<DefaultAction,
                                       HandleScrollInput<DefaultAction>>(
        sm, std::make_unique<ReplacementScroll>())));
  }

  // --- Pre-update bridge ------------------------------------------------
  {
    UIPluginPreUpdateBridge<DefaultAction> stock;
    const auto default_names = names_of(stock.systems);
    const size_t clear_idx =
        index_of_exact<ClearUIComponentChildren>(stock.systems);
    CHECK(clear_idx < stock.systems.size());

    SystemManager sm;
    register_before_ui_updates<DefaultAction>(sm);
    auto bridges = find_bridges<UIPluginPreUpdateBridge<DefaultAction>>(
        sm.update_systems_);
    CHECK(bridges.size() == 1);
    if (bridges.size() != 1) return 1;
    auto *bridge = bridges[0];

    // False path: bridge present, but target lives in another phase.
    CHECK((!replace_pre_update_system<DefaultAction,
                                      HandleScrollInput<DefaultAction>>(
        sm, std::make_unique<ReplacementPre>())));
    CHECK(names_of(bridge->systems) == default_names);

    CHECK((replace_pre_update_system<DefaultAction,
                                     ClearUIComponentChildren>(
        sm, std::make_unique<ReplacementPre>())));
    CHECK(only_slot_changed(default_names, names_of(bridge->systems),
                            clear_idx, "ReplacementPre"));
    bridge->systems[clear_idx]->once(0.f);
    CHECK(g_pre_runs == 1);
  }

  // --- Render bridge ----------------------------------------------------
  {
    UIPluginRenderBridge<DefaultAction> stock(DefaultAction::None, false);
    const auto default_names = names_of(stock.systems);
    const size_t render_idx =
        index_of_exact<RenderImm<DefaultAction>>(stock.systems);
    CHECK(render_idx < stock.systems.size());

    SystemManager sm;
    register_render_systems<DefaultAction>(sm);
    auto bridges = find_bridges<UIPluginRenderBridge<DefaultAction>>(
        sm.render_systems_);
    CHECK(bridges.size() == 1);
    if (bridges.size() != 1) return 1;
    auto *bridge = bridges[0];

    CHECK((!replace_render_system<DefaultAction, NeverRegistered>(
        sm, std::make_unique<ReplacementRender>())));
    CHECK(names_of(bridge->systems) == default_names);

    CHECK((replace_render_system<DefaultAction, RenderImm<DefaultAction>>(
        sm, std::make_unique<ReplacementRender>())));
    CHECK(only_slot_changed(default_names, names_of(bridge->systems),
                            render_idx, "ReplacementRender"));
    bridge->systems[render_idx]->once(0.f);
    CHECK(g_render_runs == 1);
  }

  // --- Split layout / post-layout bridges -------------------------------
  {
    UIPluginLayoutBridge<DefaultAction> layout_stock;
    UIPluginPostLayoutBridge<DefaultAction> post_stock;
    const auto layout_names = names_of(layout_stock.systems);
    const auto post_names = names_of(post_stock.systems);
    const size_t layout_idx =
        index_of_exact<RunAutoLayout>(layout_stock.systems);
    const size_t scroll_idx =
        index_of_exact<HandleScrollInput<DefaultAction>>(post_stock.systems);
    CHECK(layout_idx < layout_stock.systems.size());
    CHECK(scroll_idx < post_stock.systems.size());

    SystemManager sm;
    register_layout_systems<DefaultAction>(sm);
    register_post_layout_systems<DefaultAction>(sm);
    auto layouts =
        find_bridges<UIPluginLayoutBridge<DefaultAction>>(sm.update_systems_);
    auto posts = find_bridges<UIPluginPostLayoutBridge<DefaultAction>>(
        sm.update_systems_);
    CHECK(layouts.size() == 1);
    CHECK(posts.size() == 1);
    if (layouts.size() != 1 || posts.size() != 1) return 1;
    auto *layout = layouts[0];
    auto *post = posts[0];

    // False paths: the combined-bridge function does not reach split
    // bridges, and each split function stays in its own half.
    CHECK((!replace_post_update_system<DefaultAction, RunAutoLayout>(
        sm, std::make_unique<ReplacementLayout>())));
    CHECK((!replace_post_update_system<DefaultAction,
                                       HandleScrollInput<DefaultAction>>(
        sm, std::make_unique<ReplacementScroll>())));
    CHECK((!replace_layout_system<DefaultAction,
                                  HandleScrollInput<DefaultAction>>(
        sm, std::make_unique<ReplacementScroll>())));
    CHECK((!replace_post_layout_system<DefaultAction, RunAutoLayout>(
        sm, std::make_unique<ReplacementLayout>())));
    // Exact-typeid: naming a subclass does not match the stock base.
    CHECK((!replace_post_layout_system<DefaultAction, SubScroll>(
        sm, std::make_unique<ReplacementScroll>())));
    CHECK(names_of(layout->systems) == layout_names);
    CHECK(names_of(post->systems) == post_names);

    CHECK((replace_layout_system<DefaultAction, RunAutoLayout>(
        sm, std::make_unique<ReplacementLayout>())));
    CHECK(only_slot_changed(layout_names, names_of(layout->systems),
                            layout_idx, "ReplacementLayout"));
    CHECK(names_of(post->systems) == post_names);
    layout->systems[layout_idx]->once(0.f);
    CHECK(g_layout_runs == 1);

    const int scroll_runs_before = g_scroll_runs;
    CHECK((replace_post_layout_system<DefaultAction,
                                      HandleScrollInput<DefaultAction>>(
        sm, std::make_unique<ReplacementScroll>())));
    CHECK(only_slot_changed(post_names, names_of(post->systems), scroll_idx,
                            "ReplacementScroll"));
    post->systems[scroll_idx]->once(0.f);
    CHECK(g_scroll_runs == scroll_runs_before + 1);
  }

  // --- Duplicates: exactly one match or nothing -------------------------
  {
    // Duplicate bridges, target in both: false, neither half-applies.
    SystemManager sm;
    register_after_ui_updates<DefaultAction>(sm);
    register_after_ui_updates<DefaultAction>(sm);
    auto bridges = find_bridges<UIPluginPostUpdateBridge<DefaultAction>>(
        sm.update_systems_);
    CHECK(bridges.size() == 2);
    if (bridges.size() != 2) return 1;
    const auto names0 = names_of(bridges[0]->systems);
    const auto names1 = names_of(bridges[1]->systems);
    CHECK((!replace_post_update_system<DefaultAction,
                                       HandleScrollInput<DefaultAction>>(
        sm, std::make_unique<ReplacementScroll>())));
    CHECK(names_of(bridges[0]->systems) == names0);
    CHECK(names_of(bridges[1]->systems) == names1);
    CHECK(count_exact<ReplacementScroll>(bridges[0]->systems) == 0);
    CHECK(count_exact<ReplacementScroll>(bridges[1]->systems) == 0);
  }
  {
    // Duplicate slot inside one bridge: false, both stock copies stay.
    SystemManager sm;
    register_after_ui_updates<DefaultAction>(sm);
    auto bridges = find_bridges<UIPluginPostUpdateBridge<DefaultAction>>(
        sm.update_systems_);
    CHECK(bridges.size() == 1);
    if (bridges.size() != 1) return 1;
    auto *bridge = bridges[0];
    bridge->systems.push_back(
        std::make_unique<HandleScrollInput<DefaultAction>>());
    const auto dup_names = names_of(bridge->systems);
    CHECK((!replace_post_update_system<DefaultAction,
                                       HandleScrollInput<DefaultAction>>(
        sm, std::make_unique<ReplacementScroll>())));
    CHECK(names_of(bridge->systems) == dup_names);
    CHECK(count_exact<HandleScrollInput<DefaultAction>>(bridge->systems) ==
          2);
  }
  {
    // Search continues past a bridge without the target: the unique match
    // in the second bridge is the one replaced.
    SystemManager sm;
    register_before_ui_updates<DefaultAction>(sm);
    register_before_ui_updates<DefaultAction>(sm);
    auto bridges = find_bridges<UIPluginPreUpdateBridge<DefaultAction>>(
        sm.update_systems_);
    CHECK(bridges.size() == 2);
    if (bridges.size() != 2) return 1;
    const size_t clear_idx =
        index_of_exact<ClearUIComponentChildren>(bridges[0]->systems);
    CHECK(clear_idx < bridges[0]->systems.size());
    bridges[0]->systems[clear_idx] = std::make_unique<NeverRegistered>();
    const auto names0 = names_of(bridges[0]->systems);
    const auto names1 = names_of(bridges[1]->systems);
    CHECK((replace_pre_update_system<DefaultAction,
                                     ClearUIComponentChildren>(
        sm, std::make_unique<ReplacementPre>())));
    CHECK(names_of(bridges[0]->systems) == names0);
    CHECK(only_slot_changed(names1, names_of(bridges[1]->systems), clear_idx,
                            "ReplacementPre"));
  }

  // --- Exact-typeid: a registered subclass never matches its base -------
  {
    SystemManager sm;
    register_post_layout_systems<DefaultAction>(sm);
    auto posts = find_bridges<UIPluginPostLayoutBridge<DefaultAction>>(
        sm.update_systems_);
    CHECK(posts.size() == 1);
    if (posts.size() != 1) return 1;
    auto *post = posts[0];
    const size_t scroll_idx =
        index_of_exact<HandleScrollInput<DefaultAction>>(post->systems);
    CHECK(scroll_idx < post->systems.size());
    post->systems[scroll_idx] = std::make_unique<SubScroll>();
    const auto sub_names = names_of(post->systems);
    CHECK((!replace_post_layout_system<DefaultAction,
                                       HandleScrollInput<DefaultAction>>(
        sm, std::make_unique<ReplacementScroll>())));
    CHECK(names_of(post->systems) == sub_names);
    CHECK(count_exact<SubScroll>(post->systems) == 1);
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

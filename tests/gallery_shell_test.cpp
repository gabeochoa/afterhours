#define FMT_HEADER_ONLY
#include <fmt/format.h>

#define AFTER_HOURS_IMM_UI
#include "gallery_fixture.h"
#include <afterhours/ah.h>

#include <cstdio>

using namespace afterhours;
using namespace afterhours::ui;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

static std::size_t named(std::string_view name) {
  std::size_t count = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      ++count;
  return count;
}

int main() {
  gallery::Gallery screens = gallery_fixture::make_gallery();
  CHECK(screens.size() == 4);
  CHECK(screens.names() ==
        (std::vector<std::string>{"buttons", "entries", "seeded",
                                  "settings"}));
  CHECK(!screens.add({"buttons", "Tools", "again",
                      [] { return std::make_unique<System<>>(); }}));
  CHECK(!screens.add({"", "Tools", "nameless",
                      [] { return std::make_unique<System<>>(); }}));
  CHECK(!screens.create("missing"));
  CHECK(screens.category_of("Widgets") == "Components");
  CHECK(screens.category_of("") == "Uncategorised");
  const std::string listing = screens.listing();
  CHECK(listing.find("Components:") < listing.find("Tools:"));
  CHECK(listing.find("--screen=buttons") != std::string::npos);

  gallery::ScreenTree tree = gallery::tree_for(screens, screens.names());
  CHECK(tree.rows.size() == 2);
  tree.reveal(2);
  CHECK(!tree.rows[tree.cursor].header());
  CHECK(tree.rows[tree.cursor].label == "seeded");
  tree.left();
  CHECK(tree.rows[tree.cursor].header());
  tree.right();
  CHECK(!tree.rows[tree.cursor].header());
  tree.query = "SLIDER";
  tree.rebuild();
  CHECK(tree.rows.size() == 2);
  CHECK(tree.rows[1].label == "settings");
  tree.query = "tools";
  tree.rebuild();
  CHECK(tree.rows.size() == 3);
  tree.query = "no such screen";
  tree.rebuild();
  CHECK(tree.rows.empty());
  tree.move(5);
  tree.left();
  tree.right();
  CHECK(tree.cursor == 0);

  std::vector<std::string> created;
  screens.on_create = [&](std::string_view name) { created.emplace_back(name); };
  gallery::Host<DefaultAction> host(screens);
  SystemManager systems;
  auto navigator = std::make_unique<gallery::Navigator<DefaultAction>>(&host);
  navigator->handle_keys = false;
  gallery::Navigator<DefaultAction> *nav = navigator.get();
  ui::setup_with_resolution<>(
      systems, {1024, 640},
      std::make_unique<gallery::ScreenSystem<DefaultAction>>(&host),
      std::move(navigator),
      std::make_unique<gallery::HUD<DefaultAction>>(&host));

  CHECK(host.show("buttons"));
  CHECK(created == std::vector<std::string>{"buttons"});
  systems.run(1.f / 60.f);
  CHECK(named("fixture_title") == 1);
  CHECK(named("gallery_hud") == 1);
  CHECK(named("gallery_hud_index") == 1);

  CHECK(host.next());
  CHECK(host.current() == "entries");
  CHECK(host.previous());
  CHECK(host.current() == "buttons");
  CHECK(host.previous());
  CHECK(host.current() == "settings");
  CHECK(!host.show("missing"));
  CHECK(host.current() == "settings");

  nav->open();
  CHECK(nav->visible);
  CHECK(nav->tree.rows[nav->tree.cursor].label == "settings");
  systems.run(1.f / 60.f);
  systems.run(1.f / 60.f);
  CHECK(named("gallery_panel") == 1);
  CHECK(named("gallery_filter") >= 1);
  CHECK(named("gallery_details") == 1);
  CHECK(named("gallery_screen") >= 1);

  nav->tree.query = "seeded";
  nav->tree.cursor = 1;
  nav->tree.rebuild();
  auto &ctx = *EntityHelper::get_singleton_cmp<DefaultUIContext>();
  nav->activate(ctx, 1);
  CHECK(host.current() == "settings");
  systems.run(1.f / 60.f);
  CHECK(host.current() == "seeded");
  CHECK(!nav->visible);
  systems.run(1.f / 60.f);
  CHECK(named("fixture_title") == 1);
  CHECK(named("gallery_panel") == 0);

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

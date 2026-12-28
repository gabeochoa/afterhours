#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using namespace afterhours::testing;
using ui_test::ImmTestHarness;

namespace {
PendingE2ECommand run(ImmTestHarness &h, std::string name,
                      std::vector<std::string> args) {
  PendingE2ECommand cmd;
  cmd.name = std::move(name);
  cmd.args = std::move(args);
  ui_commands::HandleScrollToCommand{}.for_each_with(h.root(), cmd, 0.f);
  return cmd;
}

Entity *build_view(ImmTestHarness &h, int rows = 30) {
  h.begin_frame();
  auto view = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(200.f), pixels(100.f)})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_flex_direction(FlexDirection::Column)
                      .with_debug_name("list"));
  for (int i = 0; i < rows; i++)
    div(h.context(), mk(view.ent(), i),
        ComponentConfig{}
            .with_size(ComponentSize{percent(1.f), pixels(20.f)})
            .with_debug_name(fmt::format("row_{}", i)));
  h.layout_only();
  MeasureScrollViews measure;
  measure.for_each_with(view.ent(), view.ent().get<HasScrollView>(),
                        view.ent().get<UIComponent>(), 0.f);
  return &view.ent();
}
} // namespace

TEST(scroll_to_ends_and_offsets_by_geometry) {
  ImmTestHarness h;
  Entity *view = build_view(h);
  auto &sv = view->get<HasScrollView>();
  CHECK(sv.viewport_size.has_value());
  const float bottom = sv.bottom_offset();
  CHECK(bottom > 0.f);

  auto cmd = run(h, "scroll_to", {"list", "bottom"});
  CHECK(cmd.is_consumed() && cmd.succeeded());
  CHECK_APPROX(sv.scroll_offset.y, bottom);
  // Offset, target and last_eased together, or the next glide undoes it.
  CHECK(sv.scroll_target.y == sv.scroll_offset.y);
  CHECK(sv.last_eased_offset.y == sv.scroll_offset.y);

  CHECK(run(h, "scroll_to", {"list", "top"}).succeeded());
  CHECK(sv.scroll_offset.y == 0.f);
  CHECK(run(h, "scroll_to", {"list", "0", "137"}).succeeded());
  CHECK_APPROX(sv.scroll_offset.y, 137.f);
  // Past the end clamps to the measured extent, not to a guess.
  CHECK(run(h, "scroll_to", {"list", "0", "99999"}).succeeded());
  CHECK_APPROX(sv.scroll_offset.y, bottom);
}

TEST(scroll_into_view_shows_the_child) {
  ImmTestHarness h;
  Entity *view = build_view(h);
  auto &sv = view->get<HasScrollView>();
  CHECK(sv.scroll_offset.y == 0.f);

  auto cmd = run(h, "scroll_into_view", {"row_15"});
  CHECK(cmd.is_consumed() && cmd.succeeded());
  CHECK(sv.scroll_offset.y > 0.f);

  // Rebuild at the new offset: the row is inside the viewport now.
  const float offset = sv.scroll_offset.y;
  view = build_view(h);
  CHECK_APPROX(view->get<HasScrollView>().scroll_offset.y, offset);
  UIComponent *row = h.find("row_15");
  CHECK(row != nullptr);
  if (row) {
    const auto v = ui_commands::get_screen_rect(*view);
    const auto r = ui_commands::get_screen_rect(
        UICollectionHolder::getEntityForID(row->id).asE());
    CHECK(r.y + r.height > v.y && r.y < v.y + v.height);
  }
  // Already visible: the smallest scroll is none.
  const float before = view->get<HasScrollView>().scroll_offset.y;
  CHECK(run(h, "scroll_into_view", {"row_15"}).succeeded());
  CHECK_APPROX(view->get<HasScrollView>().scroll_offset.y, before);
}

TEST(scroll_to_row_reaches_an_unbuilt_virtual_row) {
  ImmTestHarness h;
  std::vector<size_t> built;
  Entity *list = nullptr;
  auto build = [&] {
    built.clear();
    h.begin_frame();
    auto r = virtual_list(
        h.context(), mk(h.root(), 0), 2000, 20.f,
        [&](size_t i, Entity &) { built.push_back(i); },
        ComponentConfig{}
            .with_size(ComponentSize{pixels(300), pixels(200)})
            .with_debug_name("vl"));
    list = &r.ent();
    h.layout_only();
    MeasureScrollViews measure;
    measure.for_each_with(*list, list->get<HasScrollView>(),
                          list->get<UIComponent>(), 0.f);
  };
  build();
  CHECK(!built.empty() && built.back() < 500);

  auto cmd = run(h, "scroll_to_row", {"vl", "500"});
  CHECK(cmd.is_consumed() && cmd.succeeded());
  CHECK_APPROX(list->get<HasScrollView>().scroll_offset.y,
               virtual_row_offset(*list, 500));
  build();
  bool has_500 = false;
  for (size_t i : built)
    has_500 |= i == 500;
  CHECK(has_500);

  auto past = run(h, "scroll_to_row", {"vl", "2000"});
  CHECK(past.is_consumed() && !past.succeeded());
  CHECK(past.error_message.find("2000 rows") != std::string::npos);
  CHECK(!run(h, "scroll_to_row", {"vl", "-1"}).succeeded());
  CHECK(!run(h, "scroll_to_row", {"vl", "soon"}).succeeded());
}

TEST(scroll_commands_fail_by_name) {
  ImmTestHarness h;
  build_view(h);
  div(h.context(), mk(h.root(), 9),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(50.f), pixels(20.f)})
          .with_debug_name("plain"));
  h.layout_only();

  auto not_scroll = run(h, "scroll_to", {"plain", "bottom"});
  CHECK(!not_scroll.succeeded());
  CHECK(not_scroll.error_message.find("not a scroll view") !=
        std::string::npos);
  auto no_ancestor = run(h, "scroll_into_view", {"plain"});
  CHECK(!no_ancestor.succeeded());
  CHECK(no_ancestor.error_message.find("no scrollable ancestor") !=
        std::string::npos);
  CHECK(!run(h, "scroll_to_row", {"list", "3"}).succeeded()); // not virtual
  CHECK(!run(h, "scroll_to", {"list", "sideways"}).succeeded());
  CHECK(!run(h, "scroll_to", {"list", "0", "nan"}).succeeded());
  CHECK(!run(h, "scroll_to", {"list"}).succeeded());
  // A missing name retries (the screen may not be built yet), it does not
  // pass and does not hard-fail on first sight.
  auto missing = run(h, "scroll_to", {"nope", "bottom"});
  CHECK(!missing.is_consumed());
}

TEST(the_script_parser_delivers_scroll_commands) {
  const auto path = std::filesystem::temp_directory_path() /
                    "afterhours-scroll-to-test.e2e";
  {
    std::ofstream f(path);
    f << "scroll_to list bottom\n"
         "scroll_to list 0 137\n"
         "scroll_to_row vl 500\n"
         "scroll_into_view row_15\n";
  }
  const auto cmds = parse_script(path.string());
  CHECK(cmds.size() == 4);
  if (cmds.size() == 4) {
    CHECK(cmds[0].name == "scroll_to" && cmds[0].args.size() == 2 &&
          cmds[0].args[1] == "bottom");
    CHECK(cmds[1].args.size() == 3 && cmds[1].args[2] == "137");
    CHECK(cmds[2].name == "scroll_to_row" && cmds[2].args[1] == "500");
    CHECK(cmds[3].name == "scroll_into_view" && cmds[3].args[0] == "row_15");
    for (const auto &c : cmds)
      CHECK(c.parse_error.empty());
  }
  std::filesystem::remove(path);
}

int main() { return ui_test::run_registered_tests("E2E scroll_to"); }

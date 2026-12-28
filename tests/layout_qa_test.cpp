#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/runner.h>
#include <afterhours/src/plugins/ui/layout_qa.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using namespace afterhours::testing;
using ui_test::ImmTestHarness;
namespace qa = afterhours::ui::layout_qa;

namespace {
ComponentConfig at(float x, float y, float w, float h, const char *name) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_debug_name(name);
}
bool has_issue(const qa::Report &r, qa::IssueKind kind,
               const std::string &a, const std::string &b = "") {
  for (const auto &i : r.issues)
    if (i.kind == kind &&
        ((i.element == a && (b.empty() || i.other == b)) ||
         (i.element == b && i.other == a)))
      return true;
  return false;
}
PendingE2ECommand run(ImmTestHarness &h, std::vector<std::string> args) {
  PendingE2ECommand cmd;
  cmd.name = "assert_layout_qa";
  cmd.args = std::move(args);
  ui_commands::HandleAssertLayoutQACommand{}.for_each_with(h.root(), cmd, 0.f);
  return cmd;
}
} // namespace

TEST(controls_on_controls_and_controls_under_a_hud) {
  ImmTestHarness h;
  h.begin_frame();
  button(h.context(), mk(h.root(), 0),
         at(40, 40, 140, 44, "save").with_label("Save"));
  button(h.context(), mk(h.root(), 1),
         at(120, 52, 140, 44, "cancel").with_label("Cancel"));
  button(h.context(), mk(h.root(), 2),
         at(40, 160, 140, 44, "buried").with_label("Buried"));
  // The launcher/HUD shape: opaque, higher layer, not interactive, not an
  // ancestor. On screen and inside its parent, like the control under it.
  div(h.context(), mk(h.root(), 3),
      at(20, 140, 220, 90, "hud")
          .with_custom_background(Color{20, 24, 34, 255})
          .with_render_layer(5));
  button(h.context(), mk(h.root(), 4),
         at(400, 40, 140, 44, "fine").with_label("Fine"));
  h.layout_only();

  const auto report = qa::audit({.viewport_width = 800, .viewport_height = 600});
  CHECK(report.scanned > 0);
  CHECK(has_issue(report, qa::IssueKind::Overlap, "save", "cancel"));
  CHECK(has_issue(report, qa::IssueKind::Occluded, "buried", "hud"));
  CHECK(!has_issue(report, qa::IssueKind::Overlap, "fine"));
  CHECK(!has_issue(report, qa::IssueKind::Occluded, "fine"));
  // Labels inside buttons are composition, not overlap.
  for (const auto &i : report.of(qa::IssueKind::Overlap))
    CHECK(i.element.find('"') == std::string::npos);

  const auto *save = report.bounds_of("save");
  CHECK(save != nullptr);
  if (save) {
    CHECK_APPROX(save->screen.x, 40.f);
    CHECK(save->interactive && save->visible.has_value());
  }
  CHECK(qa::summary(report).find("OCCLUDED") != std::string::npos);

  // A caller who means it can say so, by name or by pair.
  qa::Options allowed{.viewport_width = 800, .viewport_height = 600};
  allowed.ignore = {"hud"};
  allowed.allow_pair = [](const qa::ElementBounds &a,
                          const qa::ElementBounds &b) {
    return (a.name == "save" && b.name == "cancel") ||
           (a.name == "cancel" && b.name == "save");
  };
  const auto forgiven = qa::audit(allowed);
  CHECK(forgiven.of(qa::IssueKind::Overlap).empty());
  CHECK(forgiven.of(qa::IssueKind::Occluded).empty());
}

TEST(off_screen_focus_and_parent_overflow) {
  ImmTestHarness h;
  h.begin_frame();
  button(h.context(), mk(h.root(), 0),
         at(900, 40, 140, 44, "gone").with_label("Gone"));
  div(h.context(), mk(h.root(), 1), at(740, 120, 140, 44, "edge"));
  auto panel = div(h.context(), mk(h.root(), 2),
                   at(40, 220, 160, 90, "panel")
                       .with_flex_direction(FlexDirection::Column));
  div(h.context(), mk(panel.ent(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(300.f), pixels(30.f)})
          .with_debug_name("too_wide"));
  h.layout_only();

  const auto report = qa::audit({.viewport_width = 800, .viewport_height = 600});
  CHECK(has_issue(report, qa::IssueKind::OffScreen, "gone"));
  CHECK(has_issue(report, qa::IssueKind::FocusableNotVisible, "gone"));
  CHECK(has_issue(report, qa::IssueKind::PartiallyOffScreen, "edge"));
  CHECK(has_issue(report, qa::IssueKind::ParentOverflow, "too_wide", "panel"));
}

TEST(a_scroller_is_not_a_layout_bug) {
  ImmTestHarness h;
  h.begin_frame();
  auto view = div(h.context(), mk(h.root(), 0),
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(200.f), pixels(100.f)})
                      .with_overflow(Overflow::Scroll, Axis::Y)
                      .with_flex_direction(FlexDirection::Column)
                      .with_debug_name("list"));
  for (int i = 0; i < 30; i++)
    button(h.context(), mk(view.ent(), i),
           ComponentConfig{}
               .with_label(fmt::format("Row {}", i))
               .with_size(ComponentSize{percent(1.f), pixels(20.f)})
               .with_debug_name(fmt::format("row_{}", i)));
  h.layout_only();
  MeasureScrollViews measure;
  measure.for_each_with(view.ent(), view.ent().get<HasScrollView>(),
                        view.ent().get<UIComponent>(), 0.f);

  const auto report = qa::audit({.viewport_width = 800, .viewport_height = 600});
  CHECK(report.scanned > 30);
  // Rows below the fold are scrolled away, not off-screen, not focus traps
  // (Tab reveal scrolls to them), and not overlapping each other.
  CHECK(report.of(qa::IssueKind::OffScreen).empty());
  CHECK(report.of(qa::IssueKind::FocusableNotVisible).empty());
  CHECK(report.of(qa::IssueKind::Overlap).empty());
  CHECK(report.of(qa::IssueKind::ParentOverflow).empty());
  const auto *deep = report.bounds_of("row_25");
  CHECK(deep != nullptr && !deep->visible.has_value() && deep->in_scroller);
}

TEST(assert_layout_qa_command) {
  ImmTestHarness h;
  h.begin_frame();
  button(h.context(), mk(h.root(), 0),
         at(40, 40, 140, 44, "save").with_label("Save"));
  button(h.context(), mk(h.root(), 1),
         at(120, 52, 140, 44, "cancel").with_label("Cancel"));
  h.layout_only();

  auto all = run(h, {});
  CHECK(all.is_consumed() && !all.succeeded());
  CHECK(all.error_message.find("OVERLAP") != std::string::npos);
  CHECK(all.error_message.find("save") != std::string::npos);
  // Asking a narrower question gets a narrower answer.
  CHECK(run(h, {"offscreen"}).succeeded());
  CHECK(!run(h, {"overlap"}).succeeded());
  auto bad = run(h, {"everything"});
  CHECK(!bad.succeeded());
  CHECK(bad.error_message.find("not overlap") != std::string::npos);
}

TEST(an_empty_audit_is_not_a_clean_screen) {
  ImmTestHarness h;
  h.begin_frame();
  h.layout_only();
  const auto report = qa::audit({.viewport_width = 800, .viewport_height = 600});
  // The root alone may or may not render; either way clean() needs a scan.
  qa::Report empty;
  CHECK(!empty.clean());
  CHECK(report.scanned == report.elements.size());
}

TEST(a_scaled_and_clipped_control_audits_where_it_paints) {
  ImmTestHarness h;
  h.begin_frame();
  auto panel = div(h.context(), mk(h.root(), 0),
                   at(100, 100, 100, 100, "panel").with_scale(2.f));
  button(h.context(), mk(panel.ent(), 0),
         at(0, 0, 50, 20, "scaled").with_label("Scaled"));
  div(h.context(), mk(h.root(), 1),
      at(400, 100, 100, 40, "revealing")
          .with_custom_background(Color{20, 24, 34, 255})
          .with_clip_inset(0, 60, 0, 0, 8));
  h.layout_only();
  const auto report = qa::audit({.viewport_width = 800, .viewport_height = 600});
  const auto *scaled = report.bounds_of("scaled");
  CHECK(scaled != nullptr);
  if (scaled) {
    // The panel scales about its centre, so its top-left child lands at
    // 50,50 at twice its layout size.
    CHECK_APPROX(scaled->screen.x, 50.f);
    CHECK_APPROX(scaled->screen.y, 50.f);
    CHECK_APPROX(scaled->screen.width, 100.f);
    CHECK_APPROX(scaled->screen.height, 40.f);
  }
  const auto *revealing = report.bounds_of("revealing");
  CHECK(revealing && revealing->visible);
  if (revealing && revealing->visible)
    CHECK_APPROX(revealing->visible->width, 40.f);
}

int main() { return ui_test::run_registered_tests("layout QA"); }

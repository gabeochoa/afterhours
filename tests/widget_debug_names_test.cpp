// widget_debug_names_test.cpp
// Two labelled sliders on one screen have to be addressable separately by
// an e2e script, without the caller naming every instance by hand.
//
// add_missing_components() already derived "<label> <kind>" when no
// explicit debug name was set, but composite widgets clear config.label
// before init_component() — the label becomes a child div — so that branch
// never fired for them. Every slider answered to "slider", every checkbox
// to "checkbox_row", and a dropdown got no fallback at all, which left it
// unaddressable. Name lookup in ui_commands.h is exact on
// UIComponentDebug::name(), so set_slider / expect_slider /
// expect_checkbox / select_dropdown failed ambiguous or not-found, and
// kart set with_debug_name on every volume slider, dropdown, checkbox and
// debug-screen slider to work around it.
//
// The first case drives the real e2e handlers rather than only reading the
// name back, because the name is only half of it: the handlers filter on
// widget state as well, and a name that resolves to the wrong entity in
// the composite still fails a script.

#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/disclosure.h>
#include <afterhours/src/plugins/ui/setting_row.h>
#include <afterhours/src/plugins/ui/text_input/component.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using namespace afterhours::testing;

namespace {

std::string name_of(Entity &e) {
  return e.has<UIComponentDebug>() ? e.get<UIComponentDebug>().name()
                                   : std::string("<none>");
}

PendingE2ECommand pending_for(std::string name,
                              std::vector<std::string> args) {
  PendingE2ECommand pending;
  pending.name = std::move(name);
  pending.args = std::move(args);
  return pending;
}

const std::array<std::string_view, 3> kResolutions{"1280x720", "1920x1080",
                                                   "2560x1440"};

} // namespace

TEST(two_labelled_sliders_answer_separately_to_e2e) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  float master = 0.8f, music = 0.35f;
  auto a = slider(h.context(), mk(h.root(), 0), master,
                  ComponentConfig{}.with_label("master volume").with_size(
                      ComponentSize{pixels(400), pixels(44)}));
  auto b = slider(h.context(), mk(h.root(), 1), music,
                  ComponentConfig{}.with_label("music volume").with_size(
                      ComponentSize{pixels(400), pixels(44)}));
  h.layout_only();
  printf("  sliders: '%s' / '%s'\n", name_of(a.ent()).c_str(),
         name_of(b.ent()).c_str());
  CHECK(name_of(a.ent()) == "master volume slider");
  CHECK(name_of(b.ent()) == "music volume slider");

  // The script kart couldn't write. Before the fix both of these failed
  // with two elements matching 'slider', and neither name existed at all.
  auto ok_master =
      pending_for("expect_slider", {"master volume slider", "0.8"});
  ui_commands::HandleExpectSliderCommand<ui_test::TestInputAction>{}
      .for_each_with(h.root(), ok_master, 0.f);
  CHECK(ok_master.is_consumed() && ok_master.error_message.empty());
  auto ok_music = pending_for("expect_slider", {"music volume slider", "0.35"});
  ui_commands::HandleExpectSliderCommand<ui_test::TestInputAction>{}
      .for_each_with(h.root(), ok_music, 0.f);
  CHECK(ok_music.is_consumed() && ok_music.error_message.empty());

  // And they really are separate widgets: master's value doesn't satisfy
  // an expectation about music.
  auto crossed = pending_for("expect_slider", {"music volume slider", "0.8"});
  ui_commands::HandleExpectSliderCommand<ui_test::TestInputAction>{}
      .for_each_with(h.root(), crossed, 0.f);
  CHECK(crossed.is_retry());
}

TEST(labelled_checkbox_and_dropdown_answer_to_e2e) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  bool fullscreen = true, post = false;
  auto a = checkbox(h.context(), mk(h.root(), 0), fullscreen,
                    ComponentConfig{}.with_label("fullscreen"));
  auto b = checkbox(h.context(), mk(h.root(), 1), post,
                    ComponentConfig{}.with_label("post processing"));
  size_t res = 1, quality = 0;
  auto d = dropdown(h.context(), mk(h.root(), 2), kResolutions, res,
                    ComponentConfig{}.with_label("resolution"));
  auto q = dropdown(h.context(), mk(h.root(), 3), kResolutions, quality,
                    ComponentConfig{}.with_label("quality").with_size(
                       ComponentSize{pixels(400), pixels(56)}));
  h.layout_only();
  printf("  checkboxes: '%s' / '%s', dropdowns: '%s' / '%s'\n",
         name_of(a.ent()).c_str(), name_of(b.ent()).c_str(),
         name_of(d.ent()).c_str(), name_of(q.ent()).c_str());
  CHECK(name_of(a.ent()) == "fullscreen checkbox");
  CHECK(name_of(b.ent()) == "post processing checkbox");
  CHECK(name_of(d.ent()) == "resolution dropdown");
  CHECK(name_of(q.ent()) == "quality dropdown");

  auto on = pending_for("expect_checkbox", {"fullscreen checkbox", "true"});
  ui_commands::HandleExpectCheckboxCommand<ui_test::TestInputAction>{}
      .for_each_with(h.root(), on, 0.f);
  CHECK(on.is_consumed() && on.error_message.empty());
  auto off =
      pending_for("expect_checkbox", {"post processing checkbox", "false"});
  ui_commands::HandleExpectCheckboxCommand<ui_test::TestInputAction>{}
      .for_each_with(h.root(), off, 0.f);
  CHECK(off.is_consumed() && off.error_message.empty());

  // select_dropdown only needs to resolve one rendered dropdown; a
  // nameless one used to be unreachable however the script spelled it.
  auto pick = pending_for("select_dropdown", {"resolution dropdown", "1920x1080"});
  ui_commands::HandleSelectDropdownCommand<ui_test::TestInputAction>{}
      .for_each_with(h.root(), pick, 0.f);
  CHECK(pick.is_consumed() && pick.error_message.empty());
}

// Every other composite that clears its label, plus the three that take the
// label somewhere other than config.label. A stepper isn't in this list
// because it never cleared anything — the case below pins that.
TEST(the_rest_of_the_composite_family_derives_a_name) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  bool music = true;
  auto toggle = toggle_switch(h.context(), mk(h.root(), 0), music,
                              ComponentConfig{}.with_label("music"));
  std::string player;
  auto field = imm::text_input(h.context(), mk(h.root(), 1), player,
                          ComponentConfig{}.with_label("player name"));
  size_t range = 0;
  const std::array<std::string_view, 3> ranges{"Day", "Week", "Month"};
  auto segments = segmented_control(h.context(), mk(h.root(), 2), ranges,
                                    range,
                                    ComponentConfig{}.with_label("range"));
  auto progress = progress_bar(h.context(), mk(h.root(), 3), 0.5f,
                               ComponentConfig{}.with_label("loading"));
  int stars = 3;
  auto rated = rating(h.context(), mk(h.root(), 4), stars, 5,
                      ComponentConfig{}.with_label("difficulty"));
  size_t page = 0;
  const std::array<std::string_view, 3> pages{"1", "2", "3"};
  auto pager = pagination(h.context(), mk(h.root(), 5), pages, page,
                          ComponentConfig{}.with_label("tracks"));
  auto banner = alert(h.context(), mk(h.root(), 6),
                      "Your best lap is on the board",
                      ComponentConfig{}.with_label("Saved"));
  auto rule = separator(h.context(), mk(h.root(), 7),
                        SeparatorOrientation::Horizontal,
                        ComponentConfig{}.with_label("Audio"));
  auto fold = disclosure(h.context(), mk(h.root(), 8), "Advanced",
                         [](Entity &) {});
  bool sound = true;
  auto row = setting_row(h.context(), mk(h.root(), 9),
                         SettingRowConfig{}.with_label("Sound"), &sound);
  size_t team = 0;
  const std::array<std::string_view, 2> teams{"Red", "Blue"};
  auto radios = radio_group(h.context(), mk(h.root(), 10), teams, team,
                            ComponentConfig{}.with_label("team").with_size(
                                ComponentSize{pixels(300), pixels(90)}));
  h.layout_only();

  const std::vector<std::pair<std::string, std::string>> got{
      {name_of(toggle.ent()), "music toggle_switch"},
      {name_of(field.ent()), "player name text_input"},
      {name_of(segments.ent()), "range segmented_control"},
      {name_of(progress.ent()), "loading progress_bar"},
      {name_of(rated.ent()), "difficulty rating"},
      {name_of(pager.ent()), "tracks pagination"},
      {name_of(banner.ent()), "Saved alert"},
      {name_of(rule.ent()), "Audio separator"},
      {name_of(fold.ent()), "Advanced disclosure"},
      {name_of(row.ent()), "Sound setting_row"},
      {name_of(radios.ent()), "team radio_group"},
  };
  for (const auto &[actual, want] : got) {
    printf("  '%s' (want '%s')\n", actual.c_str(), want.c_str());
    CHECK(actual == want);
  }
}

TEST(an_explicit_debug_name_still_wins) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  float volume = 0.5f;
  auto s = slider(h.context(), mk(h.root(), 0), volume,
                  ComponentConfig{}
                      .with_label("master volume")
                      .with_debug_name("master_volume_slider"));
  bool on = true;
  auto c = checkbox(h.context(), mk(h.root(), 1), on,
                    ComponentConfig{}
                        .with_label("fullscreen")
                        .with_debug_name("fs_box"));
  size_t res = 0;
  auto d = dropdown(h.context(), mk(h.root(), 2), kResolutions, res,
                    ComponentConfig{}
                        .with_label("resolution")
                        .with_debug_name("res_picker"));
  bool sound = true;
  auto row = setting_row(h.context(), mk(h.root(), 3),
                         SettingRowConfig{}.with_label("Sound"), &sound,
                         ComponentConfig{}.with_debug_name("sound_row"));
  auto fold = disclosure(h.context(), mk(h.root(), 4), "Advanced",
                         [](Entity &) {}, {},
                         ComponentConfig{}.with_debug_name("adv"));
  size_t team = 0;
  const std::array<std::string_view, 2> teams{"Red", "Blue"};
  auto radios = radio_group(h.context(), mk(h.root(), 5), teams, team,
                            ComponentConfig{}
                                .with_label("team")
                                .with_debug_name("team_picker")
                                .with_size(ComponentSize{pixels(300),
                                                         pixels(90)}));
  h.layout_only();
  CHECK(name_of(s.ent()) == "master_volume_slider");
  CHECK(name_of(c.ent()) == "fs_box");
  CHECK(name_of(d.ent()) == "res_picker");
  CHECK(name_of(row.ent()) == "sound_row");
  CHECK(name_of(fold.ent()) == "adv");
  CHECK(name_of(radios.ent()) == "team_picker");
}

// Unlabelled widgets keep the names scripts already know. A dropdown is
// the one change here, and it had no name to keep.
TEST(unlabelled_widgets_keep_their_old_fallback) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  float volume = 0.5f;
  auto s = slider(h.context(), mk(h.root(), 0), volume);
  bool on = true;
  auto c = checkbox(h.context(), mk(h.root(), 1), on);
  auto t = toggle_switch(h.context(), mk(h.root(), 2), on);
  size_t res = 0;
  auto d = dropdown(h.context(), mk(h.root(), 3), kResolutions, res);
  std::string text;
  auto f = imm::text_input(h.context(), mk(h.root(), 4), text);
  size_t range = 0;
  const std::array<std::string_view, 2> ranges{"Day", "Week"};
  auto seg = segmented_control(h.context(), mk(h.root(), 5), ranges, range);
  auto banner = alert(h.context(), mk(h.root(), 6), "Body text");
  h.layout_only();
  CHECK(name_of(s.ent()) == "slider");
  CHECK(name_of(c.ent()) == "checkbox_row");
  CHECK(name_of(t.ent()) == "toggle_switch_row");
  CHECK(name_of(d.ent()) == "dropdown");
  CHECK(name_of(f.ent()) == "text_input");
  CHECK(name_of(seg.ent()) == "segmented_control");
  CHECK(name_of(banner.ent()) == "alert");
}

// A reused mk() slot has to follow its label. Naming only at creation
// would have left a relabelled slider answering to last screen's name, and
// a widget that lost its explicit name would have kept that too.
TEST(a_relabelled_widget_follows_its_label) {
  ui_test::ImmTestHarness h;
  float volume = 0.5f;
  auto build = [&](ComponentConfig config) {
    h.begin_frame();
    auto s = slider(h.context(), mk(h.root(), 0), volume, config);
    h.layout_only();
    return name_of(s.ent());
  };
  CHECK(build(ComponentConfig{}.with_label("master volume")) ==
        "master volume slider");
  CHECK(build(ComponentConfig{}.with_label("sfx volume")) ==
        "sfx volume slider");
  CHECK(build(ComponentConfig{}
                  .with_label("sfx volume")
                  .with_debug_name("named")) == "named");
  CHECK(build(ComponentConfig{}.with_label("sfx volume")) ==
        "sfx volume slider");
  CHECK(build(ComponentConfig{}) == "slider");
}

// Checked and left alone: a stepper never cleared config.label, so
// add_missing_components() was already naming it. Pinned here so the audit
// doesn't have to be redone from scratch.
TEST(a_stepper_was_already_named_from_its_label) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  size_t idx = 1;
  const std::array<std::string_view, 3> opts{"Low", "Medium", "High"};
  auto s = stepper(h.context(), mk(h.root(), 0), opts, idx,
                   ComponentConfig{}.with_label("quality").with_size(
                       ComponentSize{pixels(400), pixels(56)}));
  h.layout_only();
  CHECK(name_of(s.ent()) == "quality stepper");
}

int main() {
  return ui_test::run_registered_tests("widget debug names");
}

// Hanabi gap #632: toggle_switch hard-coded a 52x28 track, its own grey and
// a white knob, so the size a caller asked for was a box the track overflowed
// and the colours cost a tree walk per frame to repaint.
#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/setting_row.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
Entity *entity_named(ImmTestHarness &h, const std::string &name) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}
bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
struct Instant {
  Instant() { motion::set_instant(true); }
  ~Instant() { motion::set_instant(false); }
};
} // namespace

TEST(the_library_switch_is_unchanged_but_for_its_pill) {
  ImmTestHarness h;
  bool value = false;
  toggle_switch(h.context(), mk(h.root(), 0), value,
                ComponentConfig{}
                    .with_size({pixels(300), pixels(40)})
                    .with_label("Enable"));
  h.layout_only();
  UIComponent *track = h.find("toggle_track");
  UIComponent *knob = h.find("toggle_knob");
  CHECK(track && knob);
  if (!track || !knob) return;
  CHECK_APPROX(track->rect().width, 52.f);
  CHECK_APPROX(track->rect().height, 28.f);
  CHECK_APPROX(knob->rect().width, 20.f);
  // Half the track's height, not roundness 0.5, which was a quarter of it.
  Entity *t = entity_named(h, "toggle_track");
  CHECK(t && t->has<HasRoundedCorners>());
  if (t && t->has<HasRoundedCorners>())
    CHECK_APPROX(t->get<HasRoundedCorners>().radius_px.value_or(-1), 14.f);
}

TEST(a_settings_switch_at_the_reference_size) {
  Instant instant;
  for (bool on : {false, true}) {
    ImmTestHarness h;
    bool value = on;
    auto row = toggle_switch(
        h.context(), mk(h.root(), 0), value,
        ComponentConfig{}
            .with_size({pixels(300), pixels(36)})
            .with_label("Wi-Fi")
            .with_debug_name("wifi")
            .with_toggle_style(ToggleStyle{
                .track_w = 38, .track_h = 22, .pad = 2,
                .track_on = Color{40, 200, 90, 255},
                .track_off = Color{60, 64, 72, 255},
                .knob_on = Color{255, 255, 255, 255},
                .knob_off = Color{12, 12, 14, 255},
                .knob_border = Color{0, 0, 0, 90}})
            .with_toggle_indicators("I", "O"));
    h.layout_only();
    UIComponent *track = h.find("wifi_track");
    UIComponent *knob = h.find("wifi_knob");
    CHECK(track && knob && h.find("wifi_label"));
    CHECK(h.find("toggle_track") == nullptr); // named from the caller
    if (!track || !knob) continue;
    CHECK_APPROX(track->rect().width, 38.f);
    CHECK_APPROX(track->rect().height, 22.f);
    CHECK_APPROX(knob->rect().width, 18.f);
    // Inside its own box, flush with the row, knob pad from the right end.
    CHECK_APPROX(track->rect().x + track->rect().width,
                 row.cmp().rect().x + row.cmp().rect().width);
    CHECK_APPROX(knob->rect().x - track->rect().x, on ? 18.f : 2.f);
    CHECK_APPROX(knob->rect().y - track->rect().y, 2.f);
    Entity *t = entity_named(h, "wifi_track");
    Entity *k = entity_named(h, "wifi_knob");
    CHECK(same(t->get<HasColor>().color(),
               on ? Color{40, 200, 90, 255} : Color{60, 64, 72, 255}));
    // The dark theme's off knob is black, which is the recolour Hanabi walked
    // the tree for.
    CHECK(same(k->get<HasColor>().color(),
               on ? Color{255, 255, 255, 255} : Color{12, 12, 14, 255}));
    CHECK(k->has<HasBorder>() &&
          k->get<HasBorder>().border.top.color.a == 90);
    CHECK_APPROX(t->get<HasRoundedCorners>().radius_px.value_or(-1), 11.f);
    // Indicator boxes and type come off the same three numbers.
    UIComponent *ind = h.find("wifi_on_indicator");
    CHECK(ind != nullptr);
    if (ind) {
      CHECK_APPROX(ind->rect().height, 18.f);
      CHECK_APPROX(ind->font_size.value, 11.f);
    }
  }
}

TEST(two_switches_can_be_told_apart) {
  ImmTestHarness h;
  bool a = true, b = false;
  toggle_switch(h.context(), mk(h.root(), 0), a,
                ComponentConfig{}.with_debug_name("wifi").with_label("Wi-Fi"));
  toggle_switch(h.context(), mk(h.root(), 1), b,
                ComponentConfig{}.with_debug_name("vpn").with_label("VPN"));
  h.layout_only();
  CHECK(h.find("wifi_track") && h.find("vpn_track"));
  CHECK(h.find("wifi_track") != h.find("vpn_track"));
}

TEST(a_style_that_cannot_work_still_draws_a_switch) {
  ImmTestHarness h;
  bool value = true;
  toggle_switch(h.context(), mk(h.root(), 0), value,
                ComponentConfig{}.with_toggle_style(ToggleStyle{
                    .track_w = 4, .track_h = 2, .pad = 40}));
  h.layout_only();
  UIComponent *track = h.find("toggle_track");
  UIComponent *knob = h.find("toggle_knob");
  CHECK(track && knob);
  if (track && knob) {
    CHECK(track->rect().width >= track->rect().height);
    CHECK(knob->rect().width > 0.f);
    CHECK(knob->rect().x >= track->rect().x - 0.5f);
    CHECK(knob->rect().x + knob->rect().width <=
          track->rect().x + track->rect().width + 0.5f);
  }
  // An override carries the style, which is how a slot config reaches it.
  ComponentConfig merged = ComponentConfig{}.apply_overrides(
      ComponentConfig{}.with_toggle_style(
          ToggleStyle{.track_w = 38, .track_h = 22}));
  CHECK(merged.toggle_style && merged.toggle_style->track_w == 38.f);
}

TEST(the_setting_rows_own_toggle_fields_are_read) {
  Instant instant;
  {
    ImmTestHarness h;
    bool value = true;
    setting_row(h.context(), mk(h.root(), 0),
                SettingRowConfig{}.with_label("Sound").with_control_type(
                    SettingRowControlType::Toggle),
                &value, ComponentConfig{}.with_debug_name("row"));
    h.layout_only();
    UIComponent *track = h.find("setting_row_toggle_track");
    CHECK(track != nullptr);
    if (track) {
      // 44x24 and the row's green, as SettingRowConfig has always stated.
      CHECK_APPROX(track->rect().width, 44.f);
      CHECK_APPROX(track->rect().height, 24.f);
      CHECK(same(entity_named(h, "setting_row_toggle_track")
                     ->get<HasColor>()
                     .color(),
                 Color{75, 195, 95, 255}));
      CHECK_APPROX(h.find("setting_row_toggle_knob")->rect().width, 20.f);
    }
  }
  {
    ImmTestHarness h;
    bool value = true;
    setting_row(h.context(), mk(h.root(), 0),
                SettingRowConfig{}
                    .with_label("Sound")
                    .with_control_type(SettingRowControlType::Toggle)
                    .with_control_config(ComponentConfig{}.with_toggle_style(
                        ToggleStyle{.track_w = 38, .track_h = 22, .pad = 2})),
                &value, ComponentConfig{}.with_debug_name("row"));
    h.layout_only();
    UIComponent *track = h.find("setting_row_toggle_track");
    CHECK(track && std::abs(track->rect().width - 38.f) < 1.5f);
  }
}

int main() { return ui_test::run_registered_tests("toggle style"); }

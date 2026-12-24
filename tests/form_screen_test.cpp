#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/form_screen.h>

#include <cstdlib>
#include <map>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
struct Data {
  float master = 0.7f, music = 0.4f;
  bool fullscreen = true, vsync = false;
  size_t language = 1;
  int players = 4;
  std::string bar = "The Salty Fox";
};
std::vector<form::Field> table(Data &d, int *changes = nullptr) {
  auto note = [changes] { if (changes) (*changes)++; };
  return {
      form::field_section("Audio"),
      form::field_slider("Master volume", d.master),
      form::field_slider("Music", d.music),
      form::field_section("Display"),
      form::field_toggle("Fullscreen", d.fullscreen).with_on_change(note),
      form::field_toggle("VSync", d.vsync),
      form::field_dropdown("Language", {"English", "Español", "Français"},
                           d.language),
      form::field_integer("Players", d.players, 1, 8).with_on_change(note),
      form::field_text("Bar name", d.bar),
      form::field_display("Version", "1.4.2"),
  };
}
void render_frame(ImmTestHarness &h) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{24, 27, 36, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
}
} // namespace

TEST(screen_lays_out_title_body_and_footer) {
  ImmTestHarness h;
  Data d;
  h.begin_frame();
  auto r = form::settings_screen(
      h.context(), mk(h.root(), 0),
      {.title = "Settings", .reset_label = "Reset", .save_label = "Save"},
      table(d));
  CHECK(!r.changed && !r.back && !r.save && r.body != nullptr);
  CHECK(r.body->has<HasScrollView>());
  h.layout_only();
  auto *title = h.find("form_screen_title");
  auto *body = h.find("form_screen_body");
  auto *footer = h.find("form_screen_footer");
  CHECK(title && body && footer);
  if (title && body && footer) {
    CHECK(title->rect().y < body->rect().y);
    CHECK(body->rect().y + body->rect().height <= footer->rect().y + 1.f);
    CHECK(footer->rect().y + footer->rect().height <= 600.f);
    printf("  title y %.0f body %.0f..%.0f footer %.0f..%.0f\n",
           title->rect().y, body->rect().y,
           body->rect().y + body->rect().height, footer->rect().y,
           footer->rect().y + footer->rect().height);
  }
  CHECK(h.find("form_screen_back") && h.find("form_screen_reset") &&
        h.find("form_screen_save"));
}

TEST(change_detection_reads_the_data) {
  ImmTestHarness h;
  Data d;
  int changes = 0;
  auto emit = [&] {
    h.begin_frame();
    auto r = form::settings_screen(h.context(), mk(h.root(), 0),
                                   {.title = "Settings"}, table(d, &changes));
    h.layout_only();
    return r;
  };
  CHECK(!emit().changed);
  Entity *stepper = nullptr;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<HasStepperState>() && e->has<HasLeftRightListener>())
      stepper = e.get();
  CHECK(stepper != nullptr);
  if (!stepper) return;
  stepper->get<HasLeftRightListener>().cb(*stepper, 1);
  auto r = emit();
  CHECK(d.players == 5);
  CHECK(r.changed);
  CHECK(changes == 1); // the field's own on_change, once
  CHECK(!emit().changed);
  // An external write is next frame's screen, not a change event.
  d.master = 0.2f;
  CHECK(!emit().changed);
  // A shrunk option list clamps instead of indexing past it.
  d.language = 99;
  emit();
  CHECK(d.language == 2);
}

TEST(rows_keep_identity_through_a_leave) {
  ImmTestHarness h;
  struct Player { int id; std::string name; bool ready; };
  std::vector<Player> players{{7, "Gabe", true}, {9, "Rosa", true},
                              {12, "Marcus", false}};
  std::map<int, EntityID> seen;
  auto emit = [&] {
    h.begin_frame();
    seen.clear();
    form::rows(h.context(), mk(h.root(), 0), players,
               [](const Player &p) { return p.id; },
               [&](auto &row, Player &p) {
                 seen[p.id] = row.entity.id;
                 row.text(p.name);
                 row.muted(p.ready ? "ready" : "waiting");
               });
    h.layout_only();
  };
  emit();
  const auto before = seen;
  CHECK(before.size() == 3);
  players.erase(players.begin() + 1); // Rosa leaves
  emit();
  CHECK(seen.size() == 2);
  CHECK(seen[7] == before.at(7) && seen[12] == before.at(12));
}

TEST(in_rect_hosts_a_screen_in_a_legacy_rectangle) {
  ImmTestHarness h;
  Data d;
  h.begin_frame();
  form::in_rect(h.context(), mk(h.root(), 0), {120, 70, 480, 400},
                [&](Entity &host) {
                  form::settings_screen(h.context(), mk(host, 0),
                                        {.title = "Settings"}, table(d));
                });
  h.layout_only();
  auto *host = h.find("form_in_rect");
  CHECK(host != nullptr);
  if (host) {
    CHECK_APPROX(host->rect().x, 120.f);
    CHECK_APPROX(host->rect().y, 70.f);
    CHECK_APPROX(host->rect().width, 480.f);
    CHECK_APPROX(host->rect().height, 400.f);
  }
}

TEST(screen_renders_pixels) {
  ImmTestHarness h;
  Data d;
  for (int frame = 0; frame < 2; ++frame) {
    h.begin_frame();
    form::settings_screen(
        h.context(), mk(h.root(), 0),
        {.title = "Settings", .reset_label = "Reset", .save_label = "Save"},
        table(d));
    render_frame(h);
  }
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (!shot) return;
  int ink = 0;
  for (size_t i = 0; i + 3 < shot->pixels.size(); i += 4)
    if (shot->pixels[i] > 70 || shot->pixels[i + 1] > 70 ||
        shot->pixels[i + 2] > 90)
      ink++;
  printf("  settings screen ink pixels: %d\n", ink);
  CHECK(ink > 4000);
  if (const char *path = std::getenv("AH_GAPS2_SHOT")) {
    raylib::Image img{const_cast<unsigned char *>(shot->pixels.data()),
                      shot->width, shot->height, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    CHECK(raylib::ExportImage(img, path));
  }
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("form screen");
  graphics::shutdown();
  return result;
}

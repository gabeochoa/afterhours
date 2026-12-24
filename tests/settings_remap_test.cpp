#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/settings_store.h>
#include <afterhours/src/plugins/ui/remap_field.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace fs = std::filesystem;

namespace {
struct Data {
  float master = 0.8f;
  bool vsync = false;
  int players = 4;
  std::string bar = "Fox";
};
settings_store::Store<Data> make_store() {
  settings_store::Store<Data> store(
      3, settings_fields<Data>(setting_field("master", &Data::master),
                               setting_field("vsync", &Data::vsync),
                               setting_field("players", &Data::players),
                               setting_field("bar", &Data::bar)));
  store.migration(1, [](json &j) { j["vsync"] = true; return true; });
  store.migration(2, [](json &j) {
    if (j.contains("volume")) j["master"] = j.at("volume");
    return true;
  });
  return store;
}
fs::path temp_file(const char *name) {
  auto dir = fs::temp_directory_path() / "ah-settings-remap-test";
  fs::create_directories(dir);
  return dir / name;
}
void write(const fs::path &p, const std::string &s) {
  std::ofstream(p) << s;
}
std::string read_all(const fs::path &p) {
  std::ifstream in(p);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
enum Action { Jump = 1, Pause = 2, Grab = 3 };
key_remap::Mapping defaults() {
  return {{Jump, {input::KeyChord{keys::SPACE},
                  static_cast<input::GamepadButton>(7)}},
          {Pause, {input::KeyChord{keys::P}}},
          {Grab, {input::KeyChord{keys::E}}}};
}
} // namespace

TEST(store_migrates_and_tolerates_new_fields) {
  const auto path = temp_file("old.json");
  // A v1 file: no version, the old field name, a comment, a key from a
  // newer build, and nothing for fields added since.
  write(path, "{\n  // my bar\n  \"volume\": 0.25,\n  \"bar\": \"Salty\",\n"
              "  \"future_option\": {\"x\": 1}\n}\n");
  auto store = make_store();
  Data d;
  auto r = store.load(path, d);
  CHECK(r.status == settings_store::Status::Migrated && r.found_version == 1);
  CHECK(d.master == 0.25f && d.vsync && d.bar == "Salty");
  CHECK(d.players == 4); // added later: the default stands
  d.players = 6;
  CHECK(store.save(path, d));
  const std::string saved = read_all(path);
  printf("  saved: %s\n", saved.c_str());
  CHECK(saved.find("// my bar") != std::string::npos);
  CHECK(saved.find("future_option") != std::string::npos);
  CHECK(saved.find("\"_version\"") != std::string::npos);
  Data again;
  auto store2 = make_store();
  CHECK(store2.load(path, again).status == settings_store::Status::Ok);
  CHECK(again.master == 0.25f && again.players == 6 && again.bar == "Salty");
}

TEST(store_refuses_without_half_applying) {
  Data d;
  d.master = 0.9f;
  const auto missing = temp_file("absent.json");
  fs::remove(missing);
  CHECK(make_store().load(missing, d).status ==
        settings_store::Status::Missing);
  CHECK(d.master == 0.9f);

  const auto newer = temp_file("newer.json");
  write(newer, R"({"_version": 9, "master": 0.1})");
  CHECK(make_store().load(newer, d).status == settings_store::Status::TooNew);
  CHECK(d.master == 0.9f);

  const auto broken = temp_file("broken.json");
  write(broken, R"({"_version": 3, "master": 0.1, "players": "many"})");
  auto r = make_store().load(broken, d);
  CHECK(r.status == settings_store::Status::Corrupt);
  CHECK(d.master == 0.9f); // the good field did not half-apply
  write(broken, "{not json");
  CHECK(make_store().load(broken, d).status ==
        settings_store::Status::Corrupt);
  // No migration registered for a version is corrupt, not a silent skip.
  settings_store::Store<Data> bare(
      3, settings_fields<Data>(setting_field("master", &Data::master)));
  write(broken, R"({"_version": 1, "master": 0.1})");
  CHECK(bare.load(broken, d).status == settings_store::Status::Corrupt);
}

TEST(capture_conflicts_steals_and_keeps_the_other_device) {
  auto mapping = defaults();
  key_remap::Capture capture;
  capture.begin(Jump);
  // P belongs to Pause: refused, named, nothing moved.
  CHECK(capture.feed(input::KeyChord{keys::P}, mapping) ==
        key_remap::State::Conflict);
  CHECK(capture.conflicts() == std::vector<int>{Pause});
  CHECK(key_remap::binding_labels(mapping, Jump).find("Space") == 0);
  // The player insists.
  CHECK(capture.confirm_steal(mapping) == key_remap::State::Accepted);
  CHECK(key_remap::binding_labels(mapping, Pause) == "Unbound");
  const std::string jump = key_remap::binding_labels(mapping, Jump);
  printf("  jump after steal: %s\n", jump.c_str());
  CHECK(jump.find('P') != std::string::npos);
  CHECK(jump.find("Face") != std::string::npos); // pad binding survived

  // Escape cancels; a pad capture leaves the keyboard alone.
  capture.begin(Grab);
  CHECK(capture.feed(input::KeyChord{keys::ESCAPE}, mapping) ==
        key_remap::State::Cancelled);
  capture.begin(Grab);
  CHECK(capture.feed(static_cast<input::GamepadButton>(5), mapping) ==
        key_remap::State::Accepted);
  CHECK(key_remap::binding_labels(mapping, Grab).find('E') == 0);
  // Chords keep their modifiers, and Share is a choice a game can make.
  capture.begin(Pause);
  CHECK(capture.feed(input::KeyChord{keys::SPACE, input::KeyChord::MOD_CTRL},
                     mapping) == key_remap::State::Accepted);
  CHECK(key_remap::binding_labels(mapping, Pause) == "Ctrl+Space");
}

TEST(bindings_persist_by_name) {
  auto mapping = defaults();
  const std::map<int, std::string> names{
      {Jump, "jump"}, {Pause, "pause"}, {Grab, "grab"}};
  json doc = settings_store::bindings_to_json(mapping, names);
  printf("  bindings: %s\n", doc.dump().c_str());
  doc["dance"] = json::array(); // a newer build's action
  key_remap::Mapping restored{{Jump, {input::KeyChord{keys::J}}}};
  CHECK(settings_store::bindings_from_json(doc, restored, names));
  CHECK(key_remap::binding_labels(restored, Jump) ==
        key_remap::binding_labels(mapping, Jump));
  CHECK(key_remap::binding_labels(restored, Grab) == "E");
  doc["jump"] = json::parse(R"(["v1:key:99999:0:0"])");
  const auto before = key_remap::binding_labels(restored, Jump);
  CHECK(!settings_store::bindings_from_json(doc, restored, names));
  CHECK(key_remap::binding_labels(restored, Jump) == before);
}

TEST(remap_rows_render_every_state) {
  ImmTestHarness h;
  auto mapping = defaults();
  key_remap::Capture capture;
  capture.begin(Jump);
  capture.feed(input::KeyChord{keys::P}, mapping); // conflict with Pause
  const std::map<int, std::string> names{
      {Jump, "Jump"}, {Pause, "Pause"}, {Grab, "Grab"}};
  for (int frame = 0; frame < 2; ++frame) {
    h.begin_frame();
    auto body = vstack(h.context(), mk(h.root(), 0),
                       ComponentConfig{}
                           .with_size(ComponentSize{percent(1.f), percent(1.f)})
                           .with_padding(Padding::all(pixels(24)))
                           .with_gap(pixels(10)));
    label(h.context(), mk(body.ent(), 0), "Controls",
          ComponentConfig{}
              .with_size(ComponentSize{percent(1.f), pixels(44)})
              .with_font_size(28.f));
    int slot = 1;
    for (int action : {Jump, Pause, Grab})
      remap_field(h.context(), mk(body.ent(), slot++), names.at(action),
                  action, mapping, capture,
                  [&](int a) { return names.at(a); });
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
  CHECK(capture.state() == key_remap::State::Conflict);
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (!shot) return;
  int ink = 0;
  for (size_t i = 0; i + 3 < shot->pixels.size(); i += 4)
    if (shot->pixels[i] > 70 || shot->pixels[i + 1] > 70) ink++;
  printf("  controls ink pixels: %d\n", ink);
  CHECK(ink > 3000);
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
  config.height = 360;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("settings and remap");
  graphics::shutdown();
  return result;
}

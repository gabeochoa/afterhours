// The no-exceptions profile, compiled the way the profile is used.
//
// tests/Makefile builds this with -fno-exceptions and the static_assert
// below refuses anything else, so CI cannot quietly lose the flag and
// keep the green tick. It is deliberately one translation unit holding
// the profile's whole claim at once: instantiated ECS, the UI harness
// and its e2e UI commands, JSON, settings and their table, snapshot and
// codec, the e2e parsers, files.cpp with sago, and settings.cpp. The
// raylib hello has its own binary because it wants a window backend.
// docs/lite-profile.md says what is not in here and why.

#define AFTER_HOURS_ENABLE_E2E_TESTING
#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include "ui_test_harness.h"

#include <afterhours/src/core/level_scope.h>
#include <afterhours/src/library.h>
#include <afterhours/src/plugins/e2e_testing/harness.h>
#include <afterhours/src/plugins/e2e_testing/runner.h>
#include <afterhours/src/plugins/e2e_testing/screenshot_baseline.h>
#include <afterhours/src/plugins/e2e_testing/script_headers.h>
#include <afterhours/src/plugins/e2e_testing/state_commands.h>
#include <afterhours/src/plugins/e2e_testing/three_d_commands.h>
#include <afterhours/src/plugins/file_watcher.h>
#include <afterhours/src/plugins/jobs.h>
#include <afterhours/src/plugins/native_dialogs.h>
#include <afterhours/src/plugins/settings_table.h>
#include <afterhours/src/plugins/snapshot.h>
#include <afterhours/src/plugins/storage_codec.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

static_assert(AFTER_HOURS_EXCEPTIONS == 0,
              "no_exceptions_profile_test must be built with "
              "-fno-exceptions; see tests/Makefile");

using namespace afterhours;
using namespace afterhours::testing;

namespace {

struct Health : BaseComponent {
  int hp = 0;
  Health() = default;
  explicit Health(int h) : hp(h) {}
};

struct Regen : System<Health> {
  void for_each_with(Entity &, Health &health, float) override {
    health.hp += 1;
  }
};

PendingE2ECommand command(std::string name, std::vector<std::string> args) {
  PendingE2ECommand cmd;
  cmd.name = std::move(name);
  cmd.args = std::move(args);
  return cmd;
}

struct Prefs {
  int width = 1280;
  float volume = 0.5f;
  std::string name = "player";

  json to_json() const;
  static Prefs from_json(const json &j);
};

const std::vector<SettingField<Prefs>> &prefs_fields() {
  static const auto fields = settings_fields<Prefs>(
      setting_field("width", &Prefs::width),
      setting_field("volume", &Prefs::volume),
      setting_field("name", &Prefs::name));
  return fields;
}

json Prefs::to_json() const { return settings_to_json(*this, prefs_fields()); }

Prefs Prefs::from_json(const json &j) {
  // The checked way in. from_json that reaches straight for
  // j["width"].get<int>() is a programmer error on a string, and
  // programmer errors abort in this profile.
  Prefs out;
  std::string error;
  if (!settings_from_json(out, prefs_fields(), j, &error))
    return Prefs{};
  return out;
}

void write_text(const std::filesystem::path &path, const std::string &text) {
  std::ofstream(path) << text;
}

} // namespace

TEST(number_parser_keeps_the_sto_grammar) {
  CHECK(parse_number<int>("  +12") == 12);
  CHECK(!parse_number<int>("12 "));
  CHECK(!parse_number<int>("12abc"));
  const auto prefix = parse_number_prefix<int>("  +12abc");
  CHECK(prefix.value == 12 && prefix.consumed == 5);
  CHECK(parse_number<float>("0x1p3") == 8.f);
  CHECK(parse_number_prefix<unsigned long>("0x", 16).value == 0ul);
  CHECK(parse_number_prefix<unsigned long>("-1").value ==
        (std::numeric_limits<unsigned long>::max)());
  CHECK(parse_number_prefix<int>("abc").error == NumberError::Invalid);
  CHECK(parse_number_prefix<int>("").error == NumberError::Invalid);
  CHECK(parse_number_prefix<int>("2147483648").error ==
        NumberError::OutOfRange);
  CHECK(parse_number_prefix<float>("1e100").error == NumberError::OutOfRange);
  // Too small to represent normally. std::stof threw for this too.
  CHECK(parse_number_prefix<float>("1e-40").error == NumberError::OutOfRange);
  CHECK(!parse_number<int>(std::string_view("1\0" "2", 3)));
  CHECK(std::isinf(*parse_number<float>("inf")));
  CHECK(ui::theme_io::parse_float("0.5") == 0.5f);
  CHECK(!ui::theme_io::parse_float("0.5abc"));
  CHECK(!ui::theme_io::parse_float("nan"));
  CHECK(!ui::theme_io::parse_float("1e100"));
}

TEST(ecs_runs) {
  EntityCollection collection;
  collection.add_index<Health>([](const Health &h) { return h.hp; });
  Entity &a = collection.createEntity();
  a.addComponent<Health>(10);
  Entity &b = collection.createEntity();
  b.addComponent<Health>(10);
  collection.merge_entity_arrays();
  CHECK((collection.indexed<Health, int>(10).size() == 2));
  CHECK((collection.indexed<Health, float>(10.f).empty()));

  EntityHelper::set_default_collection(&collection);
  SystemManager systems;
  systems.register_update_system(std::make_unique<Regen>());
  systems.tick(collection.get_entities_for_mod(), 0.016f);
  EntityHelper::set_default_collection(nullptr);
  CHECK(a.get<Health>().hp == 11 && b.get<Health>().hp == 11);
}

TEST(json_errors_come_back) {
  const JsonParseResult bad = Json::parse_result("{nope");
  CHECK(!bad.ok() && bad.value.is_null());
  CHECK(bad.position == 1);
  CHECK(bad.error.find("JSON parse error at 1:") == 0);
  CHECK(bad.value.has_error() && bad.value.error() == bad.error);

  const JsonParseResult good = Json::parse_result(R"({"a":[1,2]})");
  CHECK(good.ok() && good.value["a"][1] == 2);
  CHECK(!good.value.has_error());

  // The spelling that already meant "do not throw" still returns null,
  // and now says why.
  const Json allowed = Json::parse("{bad", nullptr, false);
  CHECK(allowed.is_null() && allowed.has_error());

  Json infinite(std::numeric_limits<double>::infinity());
  CHECK(!infinite.try_dump());
  CHECK(infinite.error().find("JSON write error:") == 0);
  Json built = Json::object();
  built["n"] = 3;
  CHECK(built.try_dump() == R"({"n":3})");
  CHECK(Json::parse(R"({"n":3})") == built);
}

TEST(settings_file_errors_come_back) {
  files::TestRoots roots;
  const auto path = roots.temp / "prefs.json";
  settings::ProvidesSettings<Prefs> provider;
  provider.data = {800, 0.25f, "keep"};

  write_text(path, "{ not json");
  CHECK(!settings::load_from_json(&provider, path));
  CHECK(provider.data.width == 800 && provider.data.name == "keep");

  write_text(path, "// a comment the player wrote\n"
                   "{\"width\": 1024, \"volume\": 0.5, \"name\": \"ada\",}\n");
  CHECK(settings::load_from_json(&provider, path));
  CHECK(provider.data.width == 1024 && provider.data.name == "ada");

  provider.data.width = 1920;
  CHECK(settings::save_to_json(&provider, path));
  const auto saved = files::read_string(path);
  CHECK(saved && saved->find("// a comment the player wrote") !=
                      std::string::npos);
  CHECK(saved && saved->find("1920") != std::string::npos);

  // An infinity a game computed is a failed save, not a dead process,
  // and the last good file stays.
  provider.data.volume = std::numeric_limits<float>::infinity();
  CHECK(!settings::save_to_json(&provider, path));
  CHECK(files::read_string(path) == saved);

  Prefs out;
  std::string error;
  CHECK(!settings_from_json(out, prefs_fields(),
                            Json::parse(R"({"width":"wide"})"), &error));
  CHECK(error == "setting 'width': expected integer, got string");
  CHECK(!prefs_fields()[0].set_string(out, "12abc", error));
  CHECK(prefs_fields()[0].set_string(out, " 640", error) &&
        out.width == 640);
}

TEST(snapshot_and_codec_validation_comes_back) {
  const std::vector<snapshot::EntityRecord> records = {
      {.handle = EntityHandle{0, 1}, .entity_type = 0, .tags = {}, .cleanup = false},
      {.handle = EntityHandle{1, 1}, .entity_type = 0, .tags = {}, .cleanup = false}};
  const auto duplicate = snapshot::try_canonicalize(
      records, [](const EntityHandle &) { return std::string("same"); });
  CHECK(!duplicate.ok());
  CHECK(duplicate.error == "snapshot: duplicate stable identity 'same'");
  const auto empty = snapshot::try_canonicalize(
      records, [](const EntityHandle &) { return std::string{}; });
  CHECK(empty.error == "snapshot: empty stable identity");

  auto identity = [](const EntityHandle &h) {
    return "e" + std::to_string(h.slot);
  };
  auto snap = snapshot::canonicalize(records, identity);
  const std::vector<snapshot::ComponentRecord<int>> components = {
      {.entity = EntityHandle{0, 1}, .value = 1},
      {.entity = EntityHandle{9, 1}, .value = 2}};
  const std::string error = snapshot::try_add_components(
      snap, components, identity, "N", [](int v) {
        return std::vector<snapshot::Field>{{"v", std::to_string(v)}};
      });
  CHECK(error == "snapshot: component for unknown identity 'e9'");
  // Nothing landed, including the record that was fine.
  CHECK(snap.entities[0].fields.empty() && snap.entities[1].fields.empty());

  using Codec = storage::Codec<std::string>;
  const auto encode = [](const std::string &v) { return v; };
  const auto decode = [](std::string_view v) {
    return std::optional<std::string>(std::string(v));
  };
  CHECK(Codec::try_create(0, encode, decode).error ==
        "storage::Codec: version must be >= 1");
  CHECK(Codec::try_create(2, nullptr, decode).error ==
        "storage::Codec: encode/decode required");
  CHECK(Codec::try_create(2, encode, decode, {nullptr}).error ==
        "storage::Codec: empty migration");
  auto made = Codec::try_create(
      2, encode, decode,
      {[](std::string_view v) {
        return std::optional<std::string>(std::string(v) + "!");
      }});
  CHECK(made.ok());
  CHECK(made.codec->try_migration(1, [](std::string_view v) {
          return std::optional<std::string>(std::string(v));
        }) == "storage::Codec: duplicate migration for a version");
  CHECK(made.codec->decode(made.codec->encode("x")).value == "x");
  const Codec v1(1, encode, decode);
  const auto migrated = made.codec->decode(v1.encode("x"));
  CHECK(migrated.migrated() && migrated.value == "x!");
}

TEST(e2e_script_typos_fail_their_command) {
  Entity dummy;

  PendingE2ECommand args = command("x", {"12abc", "abc", "50%"});
  CHECK(args.arg_as<int>(0, -1) == 12);
  CHECK(args.arg_as<int>(1, -1) == -1);
  CHECK(!args.maybe_arg_as<float>(1));
  CHECK(args.maybe_coord_arg(2, 800.f) == 400.f);
  CHECK(!args.maybe_coord_arg(1, 800.f));

  PendingE2ECommand click = command("click", {"left", "20"});
  HandleClickCommand{}.for_each_with(dummy, click, 0.f);
  CHECK(click.is_consumed() && !click.succeeded());
  CHECK(click.error_message == "click: coordinate 'left' is not a number");

  PendingE2ECommand slider = command("set_slider", {"volume", "loud"});
  ui_commands::HandleSetSliderCommand<ui_test::TestInputAction>{}.for_each_with(dummy, slider, 0.f);
  CHECK(!slider.succeeded());
  CHECK(slider.error_message == "Invalid slider value: loud");

  PendingE2ECommand vec = command("set_player_pos", {"1", "two", "3"});
  three_d_commands::HandleSetPlayerPosCommand{}.for_each_with(dummy, vec, 0.f);
  CHECK(!vec.succeeded());

  PendingE2ECommand draws = command("expect_draw_calls_below", {"many"});
  draw_commands::HandleExpectDrawCallsBelowCommand{}.for_each_with(dummy, draws,
                                                                    0.f);
  CHECK(!draws.succeeded());

  ColorType colour{};
  CHECK(draw_commands::parse_hex_color("#102030", colour));
  CHECK(colour.r == 16 && colour.g == 32 && colour.b == 48);
  CHECK(!draw_commands::parse_hex_color("#zz2030", colour));

  int level = 1;
  state_commands::clear_states();
  state_commands::register_state_int(
      "level", [&] { return level; }, [&](int v) { level = v; });
  PendingE2ECommand bad_state = command("set_state", {"level", "abc"});
  state_commands::HandleSetStateCommand{}.for_each_with(dummy, bad_state, 0.f);
  CHECK(!bad_state.succeeded() && level == 1);
  PendingE2ECommand good_state = command("set_state", {"level", "7"});
  state_commands::HandleSetStateCommand{}.for_each_with(dummy, good_state, 0.f);
  CHECK(good_state.succeeded() && level == 7);
  state_commands::clear_states();

  CHECK(!testing::detail::parse_timeout_seconds("soon"));
  CHECK(testing::detail::parse_timeout_seconds("2.5s") == 2.5f);

  files::TestRoots roots;
  write_text(roots.temp / "bad.e2e", "wait_until soon click 1 2\n"
                                     "wait_wall later\n");
  const auto parsed = parse_script((roots.temp / "bad.e2e").string());
  CHECK(parsed.size() == 2);
  CHECK(!parsed[0].parse_error.empty());
  CHECK(!parsed[1].parse_error.empty());
  CHECK(count_e2e_scripts(roots.temp.string()) == 1);
  CHECK(count_e2e_scripts((roots.temp / "missing").string()) == 0);

  char program[] = "game";
  char timeout[] = "--timeout=2.5";
  char scale[] = "--time-scale";
  char four[] = "4";
  char *argv[] = {program, timeout, scale, four};
  const E2EArgs cli = parse_e2e_args(4, argv);
  CHECK(cli.timeout_seconds == 2.5f && cli.time_scale == 4.f);

  ScreenshotBaselineOptions options;
  options.baseline_dir = (roots.temp / "baselines").string();
  const auto missing =
      check_screenshot_baseline(roots.temp / "x.png", "x", options);
  CHECK(missing.status == ExpectScreenshotStatus::MissingBaseline);
}

TEST(files_and_callbacks) {
  files::TestRoots roots;
  CHECK(std::filesystem::is_directory(roots.save));
  files::ProvidesResourcePaths provider("profile-game", "resources");
  CHECK(provider.save_folder_path == roots.save);
  // sago resolved a real cache folder without throwing its way there.
  CHECK(provider.cache_folder_path.filename() == "profile-game");

  provider.resource_folder_path = roots.temp;
  std::filesystem::create_directories(roots.temp / "sounds");
  write_text(roots.temp / "sounds" / "a.wav", "a");
  write_text(roots.temp / "sounds" / "b.wav", "b");
  std::vector<std::string> stems;
  provider.for_resources_in_group(
      "sounds", [&](std::string stem, std::string, std::string extension) {
        CHECK(extension == ".wav");
        stems.push_back(stem);
      });
  CHECK(stems.size() == 2);
  // A missing group is a log line, not an exception out of an iterator.
  provider.for_resources_in_group("missing", [](std::string, std::string,
                                                 std::string) {});
  CHECK(provider.ensure_directory_exists(roots.temp / "made" / "deep"));
  CHECK(!provider.ensure_directory_exists(roots.temp / "sounds" / "a.wav" /
                                          "under-a-file"));

  EntityCollection collection;
  std::vector<std::string> order;
  LevelScope scope{"park", collection};
  scope.activate();
  scope.on_release_resources([&] { order.push_back("release"); });
  scope.on_clear_references([&] { order.push_back("references"); });
  const auto result = scope.unload();
  CHECK(result.ran && result.callback_failures == 0);
  CHECK((order == std::vector<std::string>{"release", "references"}));

  native_dialogs::Queue queue(native_dialogs::Backend{
      [](const native_dialogs::Request &) {
        return native_dialogs::Result{native_dialogs::Error{"no display"}};
      }});
  const auto id = queue.submit({});
  queue.process_pending();
  const auto dialog = queue.take_result(id);
  CHECK(dialog && std::holds_alternative<native_dialogs::Error>(*dialog));

  struct TextLibrary : Library<std::string> {
    std::string convert_filename_to_object(const char *, const char *) override {
      return {};
    }
    void unload(std::string) override {}
  };
  TextLibrary library;
  CHECK(library.add("a", "x").has_value());
  CHECK(library.get("a") == "x");
  CHECK(library.get(library.intern("a")) == "x");
  CHECK(!library.contains("missing"));

  // Threads are in the profile; a job that would have thrown is not.
  int delivered = 0;
  jobs::Pool pool(1, 4);
  CHECK(pool.submit([](std::stop_token) { return 42; },
                    [&](int v) { delivered = v; })
            .has_value());
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (pool.drain() == 0 && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  CHECK(delivered == 42);

  file_watcher::Watcher watcher;
  const auto started = watcher.start({roots.temp});
  CHECK(std::holds_alternative<file_watcher::Started>(started) ||
        std::holds_alternative<file_watcher::Unsupported>(started));
  watcher.stop();
}

int main() { return ui_test::run_registered_tests("no_exceptions_profile_test"); }

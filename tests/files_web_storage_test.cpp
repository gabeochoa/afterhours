// Only the JS calls are faked; reload deletes the filesystem copy.

#define AFTERHOURS_SETTINGS_OUTPUT_JSON
#include <afterhours/src/plugins/settings.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace afterhours;

#ifndef AFTERHOURS_TEST_ROOT
#error "AFTERHOURS_TEST_ROOT must name the checkout (tests/Makefile sets it)"
#endif
#ifndef __EMSCRIPTEN__
#error "this test only means something compiled as the web build"
#endif

namespace {

std::map<std::string, std::string> fake_local_storage;
bool refuse_writes = false;

int checks_run = 0;
int checks_passed = 0;
void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

struct Data {
  int volume = 50;
  std::string name = "hi";
  bool muted = false;
  static Data from_json(const json &j) {
    Data d;
    d.volume = j.value("volume", 50);
    d.name = j.value("name", std::string("hi"));
    d.muted = j.value("muted", false);
    return d;
  }
  json to_json() const {
    return {{"volume", volume}, {"name", name}, {"muted", muted}};
  }
};

} // namespace

namespace afterhours::files_plugin_internal {
int web_local_storage_set(const char *key, const char *value) {
  if (refuse_writes) return 0;
  fake_local_storage[key] = value;
  return 1;
}
int web_local_storage_get(const char *key, char *out, int capacity) {
  const auto found = fake_local_storage.find(key);
  if (found == fake_local_storage.end()) return -1;
  const std::string &value = found->second;
  if (out && capacity > 0)
    std::copy_n(value.begin(),
                std::min<std::size_t>(value.size(),
                                      static_cast<std::size_t>(capacity)),
                out);
  return static_cast<int>(value.size());
}
} // namespace afterhours::files_plugin_internal

int main() {
  std::error_code ec;
  // Canonical: macOS /var vs /private/var is not the subject.
  fs::create_directories(fs::temp_directory_path() / "afterhours-web-storage");
  const fs::path base =
      fs::canonical(fs::temp_directory_path() / "afterhours-web-storage", ec);
  fs::remove_all(base, ec);
  const fs::path save = base / "save" / "mailboy";
  fs::create_directories(save);
  const auto reload = [&] {
    fs::remove_all(base, ec);
    fs::create_directories(save);
  };

  settings::set_path_override(save);
  settings::init<Data>("mailboy", "settings.json");
  settings::get_data<Data>() = {80, "héllo 📬", true};
  check(settings::save<Data>(), "settings save on the web");
  check(fake_local_storage.size() == 1, "one file became one key");
  const auto stored = fake_local_storage.begin();
  check(stored->first ==
            "afterhours:" + (save / "settings.json").generic_string(),
        "the key carries the whole path, game name included");
  check(stored->second.starts_with("afterhours/v1/text:") &&
            stored->second.find("\"volume\": 80") != std::string::npos,
        "settings stay readable text in devtools");

  reload();
  check(!fs::exists(save / "settings.json"),
        "the reload really did empty the save directory");
  settings::get_data<Data>() = Data{};
  check(settings::load<Data>(), "settings load after a reload");
  check(settings::get_data<Data>().volume == 80 &&
            settings::get_data<Data>().name == "héllo 📬" &&
            settings::get_data<Data>().muted,
        "and every field came back, emoji included");
  check(files::file_exists(save / "settings.json"),
        "file_exists knows about a file only localStorage has");

  settings::get_data<Data>() = Data{};
  settings::SettingsLoadSystem<Data> load_system;
  load_system.once(0.0f);
  check(settings::get_data<Data>().volume == 80,
        "SettingsLoadSystem finds it too, with no filesystem precheck");

  for (const std::size_t size : {0u, 1u, 2u, 3u, 4u, 255u, 4096u}) {
    std::vector<std::uint8_t> bytes(size);
    for (std::size_t i = 0; i < size; i++)
      bytes[i] = static_cast<std::uint8_t>(i * 37 + (i % 5)); // includes NULs
    const fs::path path = save / ("blob" + std::to_string(size));
    check(files::save_file_data(path, bytes),
          "binary write of " + std::to_string(size) + " bytes");
    fs::remove(path, ec);
    const auto back = files::read_bytes(path);
    check(back && *back == bytes,
          std::to_string(size) + " binary bytes come back exactly");
  }
  {
    const std::string nasty = "\xc0\x80\xed\xa0\x80\xf0\x9f\x93";
    const fs::path path = save / "nasty";
    check(files::write_string_atomic(path, nasty), "invalid UTF-8 writes");
    check(fake_local_storage.at("afterhours:" + path.generic_string())
              .starts_with("afterhours/v1/base64:"),
          "and travels as base64 rather than as text");
    fs::remove(path, ec);
    check(files::read_string(path) == nasty, "so it comes back byte for byte");
  }

  {
    const fs::path preloaded = base / "resources" / "level.json";
    fs::create_directories(preloaded.parent_path());
    std::ofstream(preloaded) << "from the preload";
    check(files::read_string(preloaded) == "from the preload",
          "preloaded resources still read from the filesystem");

    files::set_load_file_text_callback(
        [](const fs::path &) { return std::optional<std::string>("pack"); });
    check(files::read_string(preloaded) == "pack",
          "a registered asset pack still outranks storage");
    files::set_load_file_text_callback({});
  }
  {
    const fs::path a = base / "save" / "mailboy" / "settings.json";
    const fs::path b = base / "save" / "kart" / "settings.json";
    check(files::write_string_atomic(b, "kart's"), "a second game saves");
    reload();
    check(files::read_string(b) == "kart's" &&
              files::read_string(a)->find("volume") != std::string::npos,
          "two games on one origin keep their own settings");
  }
  {
    const fs::path here = fs::current_path();
    fs::current_path(base);
    check(files::write_string_atomic("save/mailboy/./relative.txt", "same"),
          "a relative, unnormalized path writes");
    fs::current_path(here);
    fs::remove(save / "relative.txt", ec);
    check(files::read_string(save / "relative.txt") == "same",
          "and the absolute spelling finds the same key");
  }

  {
    const fs::path path = save / "too-big.bin";
    refuse_writes = true;
    check(!files::write_string_atomic(path, "nope"),
          "a save localStorage refuses isn't reported as a save");
    refuse_writes = false;
    check(files::read_string(path) == "nope",
          "the session copy is still there to play with");
    fs::remove(path, ec);
    check(!files::read_string(path), "and it's honestly gone after a reload");

    check(files::write_string_atomic(path, "mirrored-old"),
          "an earlier session copy reached localStorage");
    refuse_writes = true;
    check(!files::write_string_atomic(path, "session-new"),
          "the next save is refused");
    refuse_writes = false;
    check(files::read_string(path) == "session-new",
          "the session copy outranks the stale mirror");
    const fs::path journal = save / "stale.afh-journal";
    check(files::write_file_group(journal, {{path, "group-new"}}),
          "a session-only group writes over a mirrored member");
    check(files::read_string(path) == "group-new",
          "and its member is not shadowed by the mirror either");
    check(files::write_string_atomic(path, "mirrored-again"),
          "a later ordinary save reaches localStorage");
    fs::remove(path, ec);
    check(files::read_string(path) == "mirrored-again",
          "so the mirror counts again after a reload");
  }
  {
    const fs::path path = save / "tampered.json";
    fake_local_storage["afterhours:" + path.generic_string()] = "not ours";
    check(!files::read_string(path),
          "a value this library didn't write isn't trusted");
    fake_local_storage["afterhours:" + path.generic_string()] =
        "afterhours/v1/base64:!!!=";
    check(!files::read_string(path), "nor is base64 that doesn't decode");
  }

  {
    const fs::path journal = save / "slot1.afh-journal";
    const fs::path sheet = save / "sheet.png";
    const fs::path progress = save / "progress.json";
    const std::size_t keys_before = fake_local_storage.size();
    check(files::write_file_group(journal, {{sheet, "PNG"},
                                            {progress, "{}"}}),
          "a group writes within the session");
    check(files::read_string(sheet) == "PNG", "its members are readable there");
    check(fake_local_storage.size() == keys_before,
          "but nothing about the group reached localStorage");
    reload();
    check(!files::read_string(sheet) && !files::read_string(progress),
          "so a reload loses the group whole, never half of it");
    check(files::recover_file_group(journal) ==
              files::FileGroupRecovery::Clean,
          "and recovery sees no journal, exactly as Dec 19 promised");
  }

  if (std::system("command -v node >/dev/null 2>&1") != 0) {
    std::printf("SKIP: node isn't on PATH, so the EM_ASM bodies didn't run\n");
  } else {
    const std::string root = AFTERHOURS_TEST_ROOT;
    const std::string cmd = "node '" + root +
                            "/tests/web_sim/local_storage_js_probe.mjs' '" +
                            root + "'";
    check(std::system(cmd.c_str()) == 0,
          "the real EM_ASM bodies pass under Node (counts above)");
  }

  fs::remove_all(base, ec);
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

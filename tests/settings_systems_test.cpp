// The settings systems against real files in a temp directory: load once,
// warn once, write only when dirty, and flush on shutdown. Each scenario gets
// its own settings type, because the provider singleton is per type.
#define FMT_HEADER_ONLY
#include <istream>
#include <string>

struct TestJson {
  std::string text;
  std::string dump(int) const { return text; }
  friend std::istream &operator>>(std::istream &in, TestJson &value) {
    return in >> value.text;
  }
};
#define JSON_TYPE TestJson
#include <afterhours/src/plugins/settings.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

using namespace afterhours;
namespace fs = std::filesystem;

static int checks = 0, failures = 0, missing_warnings = 0;
static void check(bool c, const char *w) {
  ++checks;
  if (!c) { ++failures; std::printf("  FAIL: %s\n", w); }
}
template <int N> struct Data {
  std::string value;
  std::string to_string() const { return value; }
  static Data from_string(const std::string &text) { return {text}; }
};
static std::string read_file(const fs::path &path) {
  std::ifstream in(path);
  return std::string(std::istreambuf_iterator<char>(in), {});
}
static void write_file(const fs::path &path, const std::string &text) {
  std::ofstream out(path);
  out << text;
}
template <typename T> static void tick(SystemManager &sm, int frames = 1) {
  for (int i = 0; i < frames; ++i)
    sm.tick(EntityHelper::get_entities_for_mod(), 0.016f);
}

int main() {
  const auto dir = fs::temp_directory_path() /
                   ("afterhours-settings-systems-" +
                    std::to_string(std::chrono::steady_clock::now()
                                       .time_since_epoch()
                                       .count()));
  fs::create_directories(dir);
  settings::set_path_override(dir);
  log_sink_fn = [](const char *, const char *message) {
    if (std::strstr(message, "Failed to find settings")) ++missing_warnings;
  };

  // A missing file: one attempt and one warning, however long the game runs.
  {
    using T = Data<0>;
    settings::init<T>("test", "missing.txt");
    SystemManager sm;
    settings::register_update_systems<T>(sm);
    tick<T>(sm, 10);
    auto *provider = settings::get_provider<T>();
    check(missing_warnings == 1, "ten frames, one missing-file warning");
    check(provider->load_attempted && !provider->loaded,
          "the attempt is recorded even though nothing loaded");
    check(!fs::exists(dir / "missing.txt"),
          "a clean provider doesn't create the file");

    settings::get_data<T>().value = "changed but not marked";
    tick<T>(sm, 3);
    check(!fs::exists(dir / "missing.txt"),
          "mutating the data alone doesn't write; dirty is explicit");
    settings::mark_dirty<T>();
    tick<T>(sm);
    check(read_file(dir / "missing.txt") == "changed but not marked",
          "the save system writes the dirty change");
    check(!provider->dirty, "a successful write clears dirty");
  }

  // A present file: read once, left alone while clean.
  {
    using T = Data<1>;
    write_file(dir / "present.txt", "from disk");
    settings::init<T>("test", "present.txt");
    SystemManager sm;
    settings::register_update_systems<T>(sm);
    tick<T>(sm);
    check(settings::get_data<T>().value == "from disk" &&
              settings::get_provider<T>()->loaded,
          "the first frame loads it");
    write_file(dir / "present.txt", "edited behind our back");
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(1);
    fs::last_write_time(dir / "present.txt", old);
    tick<T>(sm, 10);
    check(settings::get_data<T>().value == "from disk",
          "later frames don't re-read the file over the game's data");
    check(fs::last_write_time(dir / "present.txt") == old &&
              read_file(dir / "present.txt") == "edited behind our back",
          "a clean save system touches neither mtime nor content");
    check(missing_warnings == 1, "and it never warned about this one");

    // The explicit door still re-reads, and clears a pending dirty flag
    // because the disk just won.
    settings::mark_dirty<T>();
    check(settings::load<T>() &&
              settings::get_data<T>().value == "edited behind our back" &&
              !settings::get_provider<T>()->dirty,
          "settings::load() re-reads on request");
  }

  // Shutdown, both teardown orders.
  {
    using T = Data<2>;
    settings::init<T>("test", "shutdown.txt");
    {
      SystemManager sm;
      settings::register_update_systems<T>(sm);
      tick<T>(sm);
      settings::get_data<T>().value = "last change before quit";
      settings::mark_dirty<T>();
      // No further frame: only the destructor can save this.
    }
    check(read_file(dir / "shutdown.txt") == "last change before quit",
          "dropping the SystemManager flushes the dirty change");
    settings::get_data<T>().value = "explicit flush";
    settings::mark_dirty<T>();
    check(settings::shutdown<T>() &&
              read_file(dir / "shutdown.txt") == "explicit flush",
          "settings::shutdown() flushes for the other teardown order");
    check(settings::shutdown<T>(), "a clean shutdown is already current");
  }

  // A write that can't happen leaves the change marked dirty.
  {
    using T = Data<3>;
    write_file(dir / "blocker", "not a directory");
    settings::init<T>("test", "blocker/settings.txt");
    settings::get_data<T>().value = "nowhere to go";
    settings::mark_dirty<T>();
    SystemManager sm;
    settings::register_update_systems<T>(sm);
    tick<T>(sm);
    check(settings::get_provider<T>()->dirty,
          "a failed write doesn't pretend the change reached disk");
    check(!settings::shutdown<T>(), "and shutdown reports the failure");
    settings::get_provider<T>()->dirty = false; // let the destructor rest
  }

  std::printf("  missing-file warnings across the whole run: %d\n",
              missing_warnings);
  log_sink_fn = nullptr;
  settings::clear_path_override();
  fs::remove_all(dir);
  std::printf("settings_systems_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}

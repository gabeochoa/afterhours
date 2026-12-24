#define FMT_HEADER_ONLY
#include <chrono>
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

#include <cstdio>
#include <filesystem>
#include <fstream>

struct Data {
    std::string value;
    std::string to_string() const { return value; }
    static Data from_string(const std::string &text) { return {text}; }
};

// The settings root is chosen by the files plugin (or the cwd without one);
// an app must be able to override it from code (cartographer, EXT:settings).
int main() {
    using afterhours::settings;
    namespace fs = std::filesystem;
    auto dir = fs::temp_directory_path() /
               ("afterhours-settings-path-" +
                std::to_string(
                    std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    const std::string file_name = "settings_path_test.json";
    const auto cwd_file = fs::current_path() / file_name;
    fs::remove(cwd_file);
    int failures = 0;
    auto check = [&](bool ok, const char *what) {
        if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what); }
    };

    settings::init<Data>("settings_path_test", file_name);

    settings::get_data<Data>().value = "default root";
    check(settings::save<Data>(), "save without override succeeds");
    check(fs::exists(cwd_file), "default root is the cwd without a files plugin");
    fs::remove(cwd_file);

    settings::set_path_override(dir);
    check(settings::get_save_path() == dir, "get_save_path reports the override");
    settings::get_data<Data>().value = "moved";
    check(settings::save<Data>(), "save with override succeeds");
    check(fs::exists(dir / file_name), "settings file lands in the override dir");
    check(!fs::exists(cwd_file), "nothing is written to the default root");

    settings::get_data<Data>().value = "stale";
    check(settings::load<Data>(), "load with override succeeds");
    check(settings::get_data<Data>().value == "moved",
          "load reads back the override dir's file");

    // The file it loaded from is the file it saves to, even after the root
    // moves back. A portable install shouldn't fork its settings.
    auto *provider = settings::get_provider<Data>();
    check(provider && provider->loaded_from == dir / file_name,
          "loaded_from names the file that was read");
    settings::clear_path_override();
    check(settings::get_save_path() == fs::current_path(),
          "clearing the override restores the default root");
    settings::get_data<Data>().value = "written back";
    check(settings::save<Data>(), "save after clearing the override succeeds");
    check(!fs::exists(cwd_file), "the save didn't fork a file in the default root");
    {
      std::ifstream in(dir / file_name);
      std::string text((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
      check(text == "written back", "the loaded file got the new value");
    }
    settings::forget_loaded_from<Data>();
    check(settings::save<Data>(), "save after forgetting succeeds");
    check(fs::exists(cwd_file), "forgetting restores root resolution");
    fs::remove(cwd_file);

    // Staged edits: a draft the screen can throw away, and a commit that
    // says which keys need a restart.
    int callbacks = 0;
    settings::register_on_change<Data>([&](const Data &) { ++callbacks; });
    settings::get_data<Data>().value = "live";
    check(!provider->commit_staged(), "committing no draft does nothing");
    check(callbacks == 0, "and fires no callbacks");
    Data &draft = provider->begin_staged_edit();
    draft.value = "draft";
    provider->stage_requires_restart("window_mode");
    check(settings::get_data<Data>().value == "live",
          "the draft doesn't touch live data");
    provider->discard_staged();
    check(!provider->has_staged_edit() && !provider->restart_required(),
          "discard drops the draft and its restart keys");
    check(settings::get_data<Data>().value == "live", "cancel is free");

    provider->begin_staged_edit().value = "applied";
    provider->stage_requires_restart("window_mode");
    provider->stage_requires_restart("window_mode");
    check(provider->commit_staged(), "commit applies the draft");
    check(settings::get_data<Data>().value == "applied", "live data changed");
    check(callbacks == 1, "listeners hear about it exactly once");
    check(provider->restart_required() &&
              provider->restart_required_keys.size() == 1,
          "the restart key survives the commit, once");
    check(!provider->has_staged_edit(), "the draft is gone after commit");
    provider->stage_requires_restart("too_late");
    check(provider->restart_required_keys.size() == 1,
          "marking outside a draft does nothing");

    fs::remove(cwd_file);
    fs::remove_all(dir);
    return failures ? 1 : 0;
}

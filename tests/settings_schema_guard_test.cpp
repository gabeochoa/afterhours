// The opt-in settings schema guard: another app's settings.json must survive
// being pointed at, on load and on the save that follows it.
#include <afterhours/src/plugins/settings.h>
#include <cstdio>
#include <filesystem>
#include <fstream>

struct Data {
  int volume = 50;
  std::string name = "hi";
  static Data from_json(const json &j) {
    Data d;
    d.volume = j.value("volume", 50);
    d.name = j.value("name", std::string("hi"));
    return d;
  }
  json to_json() const { return {{"volume", volume}, {"name", name}}; }
};

static std::string read_all(const std::filesystem::path &p) {
  std::ifstream f(p);
  return {(std::istreambuf_iterator<char>(f)),
          std::istreambuf_iterator<char>()};
}
static void write_all(const std::filesystem::path &p, const std::string &s) {
  std::ofstream f(p);
  f << s;
}

int main() {
  using namespace afterhours;
  using Status = settings::FileStatus;
  int checks = 0, failures = 0;
  auto check = [&](bool ok, const char *w) {
    ++checks;
    if (!ok) {
      ++failures;
      std::fprintf(stderr, "FAIL: %s\n", w);
    }
  };
  auto dir = std::filesystem::temp_directory_path() /
             "afterhours-settings-guard-test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  auto path = dir / "settings.json";

  auto guarded = [] {
    settings::ProvidesSettings<Data> p{Data{}, "settings.json"};
    p.schema_guard = settings::SchemaGuard{
        .identity = "our_app",
        .version = 2,
        .legacy_required_keys = {"volume", "name"}};
    return p;
  };

  // A fresh save stamps, and the stamp round-trips.
  {
    auto p = guarded();
    p.data.volume = 80;
    check(settings::save_to_json(&p, path), "fresh guarded save");
    check(read_all(path).find("_afterhours_settings") != std::string::npos,
          "stamp written");
    auto q = guarded();
    check(settings::load_from_json(&q, path), "stamped load");
    check(q.data.volume == 80 && q.file_status == Status::Ours,
          "ours, values intact");
    check(q.loaded_version == 2, "version reported");
  }

  // Another app's stamped file: refused on load, byte-identical after save.
  {
    const std::string foreign =
        "{\n  \"volume\": 1,\n  \"name\": \"theirs\",\n"
        "  \"_afterhours_settings\": {\"identity\": \"other_app\", "
        "\"version\": 1}\n}\n";
    write_all(path, foreign);
    auto p = guarded();
    check(!settings::load_from_json(&p, path), "foreign load refused");
    check(p.file_status == Status::Foreign, "foreign, not corrupt");
    check(p.data.volume == 50, "data untouched");
    p.data.volume = 99;
    check(!settings::save_to_json(&p, path), "foreign save refused");
    check(read_all(path) == foreign, "foreign file byte-identical");
  }

  // Corrupt and too-new are their own answers, and both keep their bytes.
  {
    write_all(path, "{ \"volume\": oops,, }\n");
    auto p = guarded();
    check(!settings::load_from_json(&p, path), "corrupt refused");
    check(p.file_status == Status::Corrupt, "corrupt status");
    check(!settings::save_to_json(&p, path), "corrupt not overwritten");
    check(read_all(path) == "{ \"volume\": oops,, }\n", "corrupt bytes kept");

    write_all(path, "[1, 2, 3]\n");
    check(!settings::load_from_json(&p, path) &&
              p.file_status == Status::Corrupt,
          "non-object is corrupt");

    write_all(path,
              "{\"volume\": 5, \"name\": \"x\", \"_afterhours_settings\": "
              "{\"identity\": \"our_app\", \"version\": 9}}\n");
    check(!settings::load_from_json(&p, path), "too-new refused");
    check(p.file_status == Status::TooNew && p.loaded_version == 9,
          "too-new says which version");
    const std::string before = read_all(path);
    check(!settings::save_to_json(&p, path) && read_all(path) == before,
          "older build does not downgrade the file");

    write_all(path,
              "{\"volume\": 5, \"_afterhours_settings\": \"our_app\"}\n");
    check(!settings::load_from_json(&p, path) &&
              p.file_status == Status::Corrupt,
          "malformed stamp is corrupt");
  }

  // An older stamped version loads, and saving restamps at ours.
  {
    write_all(path,
              "{\"volume\": 5, \"name\": \"x\", \"_afterhours_settings\": "
              "{\"identity\": \"our_app\", \"version\": 1}}\n");
    auto p = guarded();
    check(settings::load_from_json(&p, path) &&
              p.file_status == Status::Ours && p.loaded_version == 1,
          "older version loads");
    check(settings::save_to_json(&p, path), "older version saves");
    check(read_all(path).find("\"version\": 2") != std::string::npos,
          "restamped");
  }

  // Legacy by shape, foreign by missing keys, comments surviving adoption.
  {
    const std::string legacy = "// keep me\n{\n  \"volume\": 33,\n"
                               "  \"name\": \"old\",\n}\n";
    write_all(path, legacy);
    auto p = guarded();
    check(settings::load_from_json(&p, path) &&
              p.file_status == Status::Legacy && p.data.volume == 33,
          "legacy recognised by its keys");
    p.data.volume = 34;
    check(settings::save_to_json(&p, path), "legacy save adopts");
    const std::string saved = read_all(path);
    check(saved.find("// keep me") != std::string::npos,
          "comments survive adoption");
    check(saved.find("_afterhours_settings") != std::string::npos,
          "adopted file is stamped");

    write_all(path, "{\"brightness\": 3}\n");
    auto q = guarded();
    check(!settings::load_from_json(&q, path) &&
              q.file_status == Status::Foreign,
          "unmarked without our keys is foreign");
  }

  // No shape to recognise: unmarked is refused unless the app accepts it.
  {
    write_all(path, "{\"volume\": 12}\n");
    settings::ProvidesSettings<Data> p{Data{}, "settings.json"};
    p.schema_guard = settings::SchemaGuard{.identity = "our_app"};
    check(!settings::load_from_json(&p, path) &&
              p.file_status == Status::Unmarked,
          "unmarked refused by default");
    p.schema_guard->accept_unmarked = true;
    check(settings::load_from_json(&p, path) &&
              p.file_status == Status::Legacy,
          "accept_unmarked adopts");
  }

  // Unguarded providers behave exactly as before, stamp included: none.
  {
    settings::ProvidesSettings<Data> p{Data{}, "settings.json"};
    write_all(path, "{\"brightness\": 3}\n");
    check(settings::load_from_json(&p, path), "unguarded load unchanged");
    check(settings::save_to_json(&p, path), "unguarded save unchanged");
    check(read_all(path).find("_afterhours_settings") == std::string::npos,
          "no stamp without a guard");
  }

  std::filesystem::remove_all(dir);
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}

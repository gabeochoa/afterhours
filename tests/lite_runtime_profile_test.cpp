// The lite runtime profile without a window: ECS, files, and the strings.
//
// None backend, both flags off, and files.cpp compiled as its own unit so
// the dependency audit sees the leaf as well as the consumer. The format
// expectations are std::format's spellings, taken from it, because a
// profile that quietly rounded a slider readout differently would be a
// second library. The paths are the ones a narrow-string path would lose:
// accents, Japanese, and an emoji, through an atomic write, a file group
// journal, a directory walk, and a confined resolve with links in it.
// docs/lite-profile.md has the scope.

#include "lite_runtime_check.h"

#include <afterhours/ah.h>
#include <afterhours/src/exception_policy.h>
#include <afterhours/src/frame_loop.h>
#include <afterhours/src/plugins/files.h>
#include <afterhours/src/plugins/json.h>
#include <afterhours/src/plugins/ui/layout_types.h>
#include <afterhours/src/type_token.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

static_assert(AFTER_HOURS_EXCEPTIONS == 0 && AFTER_HOURS_RTTI == 0,
              "lite_runtime_profile_test must be built with -fno-exceptions "
              "-fno-rtti; see tests/Makefile");

using namespace afterhours;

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

std::string logged;

void ecs_still_runs() {
  EntityCollection collection;
  Entity &entity = collection.createEntity();
  entity.addComponent<Health>(10);
  collection.merge_entity_arrays();
  EntityHelper::set_default_collection(&collection);
  SystemManager systems;
  systems.register_update_system(std::make_unique<Regen>());
  systems.tick(collection.get_entities_for_mod(), 0.016f);
  CHECK(entity.get<Health>().hp == 11);
  CHECK(EntityQuery(collection).whereHasComponent<Health>().gen().size() == 1);
  EntityHelper::set_default_collection(nullptr);
}

void format_spellings() {
  // The specs the tree uses, at the sites it uses them.
  CHECK_TEXT(format_text("{:03} (x{:05.2f} y{:05.2f}) w{:05.2f}xh{:05.2f} {}",
                         7, 3.1f, -3.1f, 100.f, 0.f, "thing"),
             "007 (x03.10 y-3.10) w100.00xh00.00 thing");
  CHECK_TEXT(format_text("U+{:04X}", 0x1F600), "U+1F600");
  CHECK_TEXT(format_text("afterhours-test-{:08x}{:08x}", 255u, 0u),
             "afterhours-test-000000ff00000000");
  CHECK_TEXT(format_text("{:.3g} {:.3g} {:.3g}", 3.14159, 100000.0, 0.000012345),
             "3.14 1e+05 1.23e-05");
  CHECK_TEXT(format_text("{:g},{:g} {:g}x{:g}", 1.5f, 0.0001f, 1000000.f, -0.f),
             "1.5,0.0001 1e+06x-0");
  CHECK_TEXT(format_text("bug-{:04d}{:02d}{:02d}-{:02d}{:02d}{:02d}", 2026, 12,
                         5, 9, 5, 1),
             "bug-20261205-090501");
  CHECK_TEXT(format_text("color=#{:02x}{:02x}{:02x}{:02x}", 255, 0, 16, 128),
             "color=#ff001080");
  CHECK_TEXT(format_text("{:.0f} {:.1f} {:.2f} {:.3f} {:.4f}", 2.5, 2.25, 1.005,
                         1.23456, 0.00005),
             "2 2.2 1.00 1.235 0.0001");
  CHECK_TEXT(format_text("{}% {}/{} {}", 50, 1, 3, "entity_7"), "50% 1/3 entity_7");

  // Shortest round trip, float and double kept apart, and the ends.
  CHECK_TEXT(format_text("{} {} {} {}", 0.1, 1.0 / 3, 1e20, 123456.789),
             "0.1 0.3333333333333333 1e+20 123456.789");
  CHECK_TEXT(format_text("{} {} {}", 0.1f, 3.1415927f, 1000000.f),
             "0.1 3.1415927 1e+06");
  CHECK_TEXT(format_text("{} {} {} {}", INFINITY, -INFINITY, NAN, -0.0),
             "inf -inf nan -0");
  CHECK_TEXT(format_text("[{:08f}] [{:08f}]", INFINITY, NAN),
             "[     inf] [     nan]");
  CHECK_TEXT(format_text("{:.2f}", 1e20), "100000000000000000000.00");
  CHECK_TEXT(format_text("{:a} {:e} {:F} {:G}", 1.5, 12345.678, INFINITY, 1e20),
             "1.8p+0 1.234568e+04 INF 1E+20");

  CHECK_TEXT(format_text("{:+} [{: }] {:#x} {:#o} {:#b} {:08d}", 5, 5, 255, 8, 5,
                         -42),
             "+5 [ 5] 0xff 010 0b101 -0000042");
  CHECK_TEXT(format_text("{} {:d} {} {:d} {:c}", true, true, 'a', 'a', 65),
             "true 1 a 97 A");
  CHECK_TEXT(format_text("[{:8}] [{:^8}] [{:*^9}] {:.3s}", "hi", "hi", "hi",
                         "hello"),
             "[hi      ] [   hi   ] [***hi****] hel");
  CHECK_TEXT(format_text("{{}} {1} {0} {1}", 1, 2), "{} 2 1 2");
  CHECK_TEXT(format_text("{} {}", std::numeric_limits<long long>::min(),
                         std::numeric_limits<unsigned long long>::max()),
             "-9223372036854775808 18446744073709551615");
  // Files still has log lines with a %s and an argument behind it. The
  // argument is checked and the line is the line, as std::format left it.
  CHECK_TEXT(format_text("Created directory: %s", "unused"),
             "Created directory: %s");
  CHECK_TEXT(format_text("{:p} {}", reinterpret_cast<void *>(0x1234), nullptr),
             "0x1234 0x0");

  // The library's own types, through lite_formatter and to_string.
  CHECK_TEXT(format_text("{}", ui::Dim::ScreenPercent), "ScreenPercent");
  CHECK_TEXT(format_text("{}", ui::Axis::X), "X-Axis");
  CHECK_TEXT(format_text("{}", ui::pixels(12.5f)),
             "Size(dim: Pixels, value: 12.5, strictness: 1, "
             "screen_reference: LayoutAxis)");
  ui::Size percent_size;
  percent_size.dim = ui::Dim::Percent;
  percent_size.value = 0.1234567f;
  CHECK_TEXT(ui::to_string(percent_size),
             "Size(dim: Percent, value: 0.123457, strictness: 1, "
             "screen_reference: LayoutAxis)");
  CHECK_TEXT(format_text("{}", percent_size),
             "Size(dim: Percent, value: 0.1234567, strictness: 1, "
             "screen_reference: LayoutAxis)");

  log_sink_fn = [](const char *, const char *message) { logged = message; };
  log_info("slider {} at {:.1f}%", ui::Dim::Pixels, 42.25f);
  CHECK_TEXT(logged, "slider Pixels at 42.2%");
  int once = 0;
  for (int i = 0; i < 3; i++) {
    logged.clear();
    log_once_per(time_span::minutes(1), VENDOR_LOG_WARN, "once {}", 1);
    once += logged == "once 1" ? 1 : 0;
  }
  CHECK(once == 1);
  log_sink_fn = nullptr;
}

void path_spellings() {
#ifdef _WIN32
  CHECK_TEXT(fs::path("C:\\a\\b.txt").filename().string(), "b.txt");
  CHECK_TEXT(fs::path("C:\\a\\b.txt").parent_path().string(), "C:\\a");
  CHECK(fs::path("C:\\a").is_absolute());
  CHECK_TEXT(fs::path("C:\\a").root_name().string(), "C:");
  CHECK(fs::path("C:foo").is_relative());
  CHECK_TEXT(fs::path("C:foo").filename().string(), "foo");
  CHECK(fs::path("\\\\server\\share\\file").is_absolute());
  CHECK_TEXT(fs::path("\\\\server\\share\\file").root_name().string(),
             "\\\\server\\share");
  CHECK_TEXT((fs::path("a") / "b").string(), "a\\b");
  CHECK_TEXT(fs::path("a\\.\\b\\..\\c").lexically_normal().string(), "a\\c");
#else
  CHECK_TEXT(fs::path("/a//b/").parent_path().string(), "/a//b");
  CHECK(fs::path("/a//b/").filename().empty());
  CHECK_TEXT(fs::path("a/./b/../c").lexically_normal().string(), "a/c");
  CHECK_TEXT(fs::path("a/b/..").lexically_normal().string(), "a/");
  CHECK_TEXT(fs::path("a/..").lexically_normal().string(), ".");
  CHECK_TEXT(fs::path("/a/../../b").lexically_normal().string(), "/b");
  CHECK_TEXT(fs::path("foo.tar.gz").stem().string(), "foo.tar");
  CHECK_TEXT(fs::path("foo.tar.gz").extension().string(), ".gz");
  CHECK_TEXT(fs::path(".hidden").stem().string(), ".hidden");
  CHECK(fs::path(".hidden").extension().empty());
  CHECK_TEXT((fs::path("a") / "/b").string(), "/b");
  CHECK_TEXT((fs::path("a") / "").string(), "a/");
  CHECK(fs::path("a//b") == fs::path("a/b"));
  CHECK(fs::path("a/") != fs::path("a"));
  CHECK(fs::path("/a").is_absolute() && fs::path("a").is_relative());
  std::string parts;
  for (const fs::path &part : fs::path("/a//b/"))
    parts += "<" + part.string() + ">";
  CHECK_TEXT(parts, "</><a><b><>");
#endif

  // The conversion a Windows path is stored through, tested where there
  // is no Windows. An emoji is a surrogate pair and bad bytes are not a
  // path that quietly becomes another one.
  const std::string unicode = "café 😀 日本";
  const std::u16string wide = fs::detail::utf8_to_utf16(unicode);
  CHECK(wide.size() == 10);
  CHECK_TEXT(fs::detail::utf16_to_utf8(wide), unicode);
  CHECK_TEXT(fs::detail::utf16_to_utf8(fs::detail::utf8_to_utf16("\xff\x80"
                                                                 "a")),
             "��a");
  CHECK_TEXT(fs::path(unicode).string(), unicode);
  CHECK(fs::path(unicode).u8string().size() == unicode.size());
}

void files_on_disk() {
  files::TestRoots roots;
  std::error_code ec;
  CHECK(fs::is_directory(roots.save, ec) && !ec);
  CHECK(!fs::exists(roots.root / "missing", ec) && !ec);
  CHECK(!fs::is_regular_file(roots.root / "missing", ec) && ec);
  ec.clear();
  CHECK(!fs::remove(roots.root / "missing", ec) && !ec);
  CHECK(fs::remove_all(roots.root / "missing", ec) == 0 && !ec);
  CHECK(!read_whole_file(roots.root / "missing").has_value());
  CHECK(!read_whole_file(roots.root).has_value());

  const fs::path dir = roots.save / "café 日本 😀" / "naïve";
  CHECK(fs::create_directories(dir, ec) && !ec);
  CHECK(!fs::create_directories(dir, ec) && !ec);
  CHECK(!fs::create_directory(dir, ec) && !ec);
  const fs::path file = dir / "résumé-😀.txt";
  CHECK(files::write_string_atomic(file, "héllo\n"));
  CHECK(files::read_string(file) == std::optional<std::string>("héllo\n"));
  CHECK(files::write_string_atomic(dir / "empty", ""));
  CHECK(files::read_bytes(dir / "empty")->empty());
  CHECK(fs::equivalent(file, dir / "." / "résumé-😀.txt", ec));
  CHECK(fs::canonical(file, ec) == fs::canonical(dir, ec) / "résumé-😀.txt");
  CHECK(fs::weakly_canonical(dir / "not" / ".." / "yet.txt", ec) ==
        fs::canonical(dir, ec) / "yet.txt");
  CHECK(fs::absolute("relative.txt", ec).is_absolute());

  const fs::file_time_type before = fs::last_write_time(file, ec);
  CHECK(!ec && before.nanoseconds > 0);
#ifndef _WIN32
  usleep(20000);
#endif
  CHECK(files::write_string_atomic(file, "héllo again\n"));
  CHECK(fs::last_write_time(file, ec) > before);

  // A journal holds its member paths as UTF-8, so a group is where a
  // narrow-string path would come back as a different file.
  const fs::path journal = dir / "save.journal";
  CHECK(files::write_file_group(
      journal, {{dir / "one-😀.txt", "one"}, {dir / "日本.txt", "two"}}));
  CHECK(files::read_string(dir / "one-😀.txt") ==
        std::optional<std::string>("one"));
  CHECK(files::read_string(dir / "日本.txt") ==
        std::optional<std::string>("two"));
  CHECK(files::recover_file_group(journal) ==
        files::FileGroupRecovery::Clean);

  std::vector<std::string> names;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end;
       it.increment(ec))
    names.push_back(it->path().filename().string());
  CHECK(names.size() == 4);
  bool saw_unicode = false;
  for (const std::string &name : names)
    saw_unicode = saw_unicode || name == "résumé-😀.txt";
  CHECK(saw_unicode);

  int walked = 0;
  for (fs::recursive_directory_iterator it(roots.save, ec), end;
       !ec && it != end; it.increment(ec))
    walked += it->is_regular_file(ec) ? 1 : 0;
  CHECK(walked == 4);

#ifndef _WIN32
  // A directory nobody may open: skipped when asked, an error when not.
  const fs::path closed = roots.save / "closed";
  CHECK(fs::create_directories(closed, ec));
  CHECK(files::write_string_atomic(closed / "hidden.txt", "x"));
  chmod(closed.c_str(), 0);
  int skipped = 0;
  for (fs::recursive_directory_iterator
           it(roots.save, fs::directory_options::skip_permission_denied, ec),
       end;
       it != end; it.increment(ec))
    skipped += it->path().filename() == "hidden.txt" ? 1 : 0;
  CHECK(skipped == 0 && !ec);
  fs::recursive_directory_iterator strict(roots.save, ec);
  while (!ec && strict != fs::recursive_directory_iterator())
    strict.increment(ec);
  CHECK(ec == std::errc::permission_denied);
  chmod(closed.c_str(), 0755);
  ec.clear();

  // Confinement is the caller that cannot be handed a tidied path where a
  // resolved one was promised.
  const fs::path outside = roots.root / "outside";
  CHECK(fs::create_directories(outside, ec));
  CHECK(::symlink(outside.c_str(), (dir / "escape").c_str()) == 0);
  CHECK(::symlink(dir.c_str(), (dir / "inside").c_str()) == 0);
  CHECK(!files::resolve_confined(dir, "escape/secret.txt").has_value());
  CHECK(!files::resolve_confined(dir, "../escape.txt").has_value());
  const auto inside = files::resolve_confined(dir, "inside/résumé-😀.txt");
  CHECK(inside && files::read_string(*inside) ==
                      std::optional<std::string>("héllo again\n"));
  CHECK(fs::is_symlink(dir / "escape", ec));
#endif

  // The virtual seam still answers before the disk does.
  files::set_load_file_text_callback(
      [](const fs::path &p) -> std::optional<std::string> {
        return p.filename() == "packed.txt"
                   ? std::optional<std::string>("from the pack")
                   : std::nullopt;
      });
  CHECK(files::read_string(dir / "packed.txt") ==
        std::optional<std::string>("from the pack"));
  files::set_load_file_text_callback(nullptr);

  // A temp left by a process that is not there any more.
  const fs::path temp = dir / "save.txt.999999.0.afh-tmp";
  CHECK(write_whole_file(temp, {'x'}));
  CHECK(files::sweep_temp_files(roots.save) == 1);
  CHECK(!fs::exists(temp, ec));

  // Resources through the provider, which is how a game reaches them.
  files::init("lite-runtime-test");
  files::ProvidesResourcePaths *provider = files::get_provider();
  CHECK(provider != nullptr);
  if (provider) {
    CHECK(provider->save_folder_path == roots.save);
    provider->resource_folder_path = roots.root / "resources";
    CHECK(fs::create_directories(provider->resource_folder_path / "sprites",
                                 ec));
    CHECK(files::write_string_atomic(
        provider->resource_folder_path / "sprites" / "café.png", "not a png"));
    int resources = 0;
    files::for_resources_in_group(
        "sprites", [&](std::string stem, std::string, std::string extension) {
          resources++;
          CHECK_TEXT(stem, "café");
          CHECK_TEXT(extension, ".png");
        });
    CHECK(resources == 1);
    CHECK(!files::get_executable_dir().empty());
  }
}

void json_and_the_clock() {
  const JsonParseResult parsed =
      Json::parse_result("{\"name\": \"café 😀\", \"hp\": 10}");
  CHECK(parsed.ok());
  CHECK(parsed.value["hp"].get<int>() == 10);
  CHECK(parsed.value.dump().find("café") != std::string::npos);
  CHECK(!Json::parse_result("{").ok());

  frame_loop::set_mode(frame_loop::Mode::OnDemand);
  CHECK(!frame_loop::wait_for_frame_request(1));
  frame_loop::request_frame();
  CHECK(frame_loop::wait_for_frame_request(1000));
  frame_loop::set_mode(frame_loop::Mode::Continuous);
  CHECK(steady_now_ns() > 0);
  CHECK(time_span::minutes(1).nanoseconds == 60000000000);
}

} // namespace

int main() {
  ecs_still_runs();
  format_spellings();
  path_spellings();
  files_on_disk();
  json_and_the_clock();
  return lite_test::finish("lite_runtime_profile_test");
}

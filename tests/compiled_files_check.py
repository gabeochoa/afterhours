#!/usr/bin/env python3
"""Write the same files and theme compiled and header-only.

The files and theme tests are where the protocol and the format are
tested, kill-between-stages included. This is where the move is, and
the move has a linking claim in it: a UI game must not gain files.cpp
for a theme. So there are two games. The theme game names core and ui
and nothing else, and header-only it links no afterhours unit at all.
The files game names core and files, and header-only it compiles the
files.cpp it always did. Both have to answer byte for byte what the
same source answers in the other mode.

The virtual-file callback is registered through the files spelling in
the theme game on purpose. The callbacks moved to the seam, and a pack
that stopped serving a theme would be the quiet way to break this.

    python3 tests/compiled_files_check.py [--cxx clang++]
        [--brew-include /opt/homebrew/include]
"""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

THEME = r'''
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>

#include "src/plugins/files.h"
#include "src/plugins/ui/theme_io.h"

using namespace afterhours;
using namespace afterhours::ui;
namespace fs = std::filesystem;
namespace tio = theme_io;

void show(const char *what, const Theme &t) {
  std::printf("%s primary=%s background=%s font_muted=%s roundness=%.3f "
              "ui_scale=%.3f click=%d highlight=%d\n",
              what, tio::format_color(t.primary).c_str(),
              tio::format_color(t.background).c_str(),
              tio::format_color(t.font_muted).c_str(), t.roundness,
              t.ui_scale, static_cast<int>(t.click_activation_mode),
              static_cast<int>(t.highlight_mode));
}

int main() {
  std::error_code ec;
  fs::remove_all("data", ec);
  fs::create_directories("data");

  // A hand-edited file: a comment, a partial override, a clamp, a typo
  // and a line that is not a setting at all.
  Theme theme;
  const auto result = tio::read_into(
      "# mine\n"
      "primary = #47A8BD\n"
      "FontMuted = #11223344 # trailing note\n"
      "roundness = 0.25\n"
      "ui_scale = 99\n"
      "click_activation_mode = Press\n"
      "highlight_mode = follows_most_recent_input\n"
      "primry = #000000\n"
      "background = not-a-color\n"
      "just some words\n",
      theme);
  std::printf("applied=%d errors=%d normalize=%s snake=%s trim=[%.*s] "
              "float=%.2f/%d color=%d\n",
              result.applied, result.errors,
              tio::normalize("Font_Muted-X").c_str(),
              tio::to_snake("FontMuted").c_str(),
              static_cast<int>(tio::trim("  x y\t").size()),
              tio::trim("  x y\t").data(),
              tio::parse_float("1.5").value_or(-1.f),
              tio::parse_float("1.5abc").has_value(),
              tio::parse_color("#FFF").has_value());
  show("parsed", theme);
  std::printf("--- written ---\n%s--- end ---\n",
              tio::to_string(theme).c_str());

  std::printf("save=%d\n", tio::save(theme, "data/app.theme"));
  const auto loaded = tio::load("data/app.theme");
  std::printf("loaded=%d same=%d\n", loaded.has_value(),
              loaded && tio::to_string(*loaded) == tio::to_string(theme));
  std::printf("missing=%d\n", tio::load("data/nope.theme").has_value());

  // Registered through the files plugin, read by theme loading, with no
  // file on disk and no files unit on the link line.
  files::set_load_file_text_callback([](const fs::path &path) {
    if (path.filename() == "pack.theme")
      return std::optional<std::string>("primary = #FF0000\n"
                                        "roundness = 0.75\n");
    return std::optional<std::string>{};
  });
  const auto packed = tio::load("data/pack.theme");
  if (packed)
    show("packed", *packed);
  files::set_load_file_text_callback(nullptr);
  std::printf("packed gone=%d\n", tio::load("data/pack.theme").has_value());

  // Hot reload: seed what is not there, then take an edit, then refuse
  // an empty file rather than swapping in a default theme.
  imm::ThemeDefaults::get().theme = theme;
  tio::HotReloadTheme hot("data/hot.theme", 0.25f);
  hot.once(0.f);
  std::printf("seeded=%d iterate=%d\n", fs::exists("data/hot.theme"),
              hot.should_iterate());
  files::write_string_atomic("data/hot.theme",
                             "primary = #00FF00\nroundness = 0.5\n");
  fs::last_write_time("data/hot.theme",
                      fs::last_write_time("data/hot.theme") +
                          std::chrono::seconds(5));
  hot.once(1.f);
  show("hot", imm::ThemeDefaults::get().theme);
  files::write_string_atomic("data/hot.theme", "");
  fs::last_write_time("data/hot.theme",
                      fs::last_write_time("data/hot.theme") +
                          std::chrono::seconds(5));
  hot.once(1.f);
  show("kept", imm::ThemeDefaults::get().theme);
  std::printf("sizeof theme %zu hot %zu\n", sizeof(Theme),
              sizeof(tio::HotReloadTheme));
  return 0;
}
'''

FILES = r'''
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "src/plugins/files.h"

using namespace afterhours;
namespace fs = std::filesystem;

std::string read_or(const fs::path &path, const char *fallback) {
  const auto got = files::read_string(path);
  return got ? *got : fallback;
}

int main() {
  std::error_code ec;
  fs::remove_all("data", ec);
  fs::create_directories("data/sub");
  fs::create_directories("outside");

  // Atomic writes, parents made, bytes as well as text, and a missing
  // file that is nullopt rather than an exception.
  std::printf("write=%d overwrite=%d read=%s bytes=%zu missing=%d "
              "exists=%d%d dir=%d\n",
              files::write_string_atomic("data/nested/deeper/f.txt", "one"),
              files::write_string_atomic("data/nested/deeper/f.txt", "two!"),
              read_or("data/nested/deeper/f.txt", "?").c_str(),
              files::read_bytes("data/nested/deeper/f.txt")->size(),
              files::read_string("data/nope").has_value(),
              files::file_exists("data/nested/deeper/f.txt"),
              files::file_exists("data/nope"),
              files::directory_exists("data/nested"));
  const std::vector<std::uint8_t> raw{0, 1, 2, 250, 255};
  files::save_file_data("data/raw.bin", raw);
  std::printf("raw same=%d text=%s\n",
              files::load_file_data("data/raw.bin") == raw,
              files::load_file_text("data/nested/deeper/f.txt")->c_str());

  // The virtual seam, both spellings, and falling through to disk.
  files::set_load_file_data_callback([](const fs::path &path) {
    if (path.filename() == "pack.bin")
      return std::optional<std::vector<std::uint8_t>>{{7, 8, 9}};
    return std::optional<std::vector<std::uint8_t>>{};
  });
  files::set_load_file_text_callback([](const fs::path &path) {
    if (path.filename() == "pack.txt")
      return std::optional<std::string>("from the pack");
    return std::optional<std::string>{};
  });
  std::printf("virtual bytes=%zu text=%s exists=%d disk=%s\n",
              files::read_bytes("data/pack.bin")->size(),
              read_or("data/pack.txt", "?").c_str(),
              files::file_exists("data/pack.txt"),
              read_or("data/nested/deeper/f.txt", "?").c_str());
  files::set_load_file_data_callback(nullptr);
  files::set_load_file_text_callback(nullptr);

  // Confined paths: in, folded, escaping, absolute, and a symlink out.
  fs::create_directory_symlink(fs::absolute("outside"), "data/escape", ec);
  const auto plain = files::resolve_confined("data", "sub/../a.txt");
  std::printf("confined plain=%s escape=%d absolute=%d symlink=%d "
              "within=%d%d\n",
              plain ? plain->filename().string().c_str() : "?",
              files::resolve_confined("data", "../x").has_value(),
              files::resolve_confined("data", "/x").has_value(),
              files::resolve_confined("data", "escape/x").has_value(),
              files::path_within_root("data", "data/sub"),
              files::path_within_root("data", "data_backup"));

  // A group, a clean recovery, a journal left by a writer that died
  // between members (the hook throws where the tests fork and kill),
  // and a journal nobody should trust.
  const fs::path journal = "data/save.afh-journal";
  std::printf("group=%d sheet=%s clean=%d\n",
              files::write_file_group(
                  journal, {{"data/sheet.txt", "sheet: blank\n"},
                            {"data/progress.txt", "submissions: 0\n"}}),
              read_or("data/sheet.txt", "?").c_str(),
              static_cast<int>(files::recover_file_group(journal)));
  files::set_file_group_stage_hook(
      [](files::FileGroupStage stage, std::size_t index) {
        if (stage == files::FileGroupStage::TargetApplied && index == 0)
          throw std::runtime_error("died here");
      });
  bool died = false;
  try {
    files::write_file_group(
        journal, {{"data/sheet.txt", "sheet: submitted\n"},
                  {"data/progress.txt", "submissions: 1\n"}});
  } catch (const std::runtime_error &) {
    died = true;
  }
  files::set_file_group_stage_hook(nullptr);
  std::printf("died=%d mixture=%s/%s recovered=%d pair=%s/%s journal=%d\n",
              died, read_or("data/sheet.txt", "?").c_str(),
              read_or("data/progress.txt", "?").c_str(),
              static_cast<int>(files::recover_file_group(journal)),
              read_or("data/sheet.txt", "?").c_str(),
              read_or("data/progress.txt", "?").c_str(),
              fs::exists(journal));
  files::write_string_atomic(journal, "afterhours-file-group/1\nrubbish");
  std::printf("corrupt=%d kept=%d refused=%d\n",
              static_cast<int>(files::recover_file_group(journal)),
              fs::exists(journal),
              files::write_file_group(journal, {{"data/sheet.txt", "x"}}));
  fs::remove(journal, ec);
  std::printf("empty group=%d duplicate=%d\n",
              files::write_file_group(journal, {}),
              files::write_file_group(
                  journal, {{"data/sheet.txt", "x"}, {"data/sheet.txt", "y"}}));

  // Leftover temps from a process that is gone, and a file that only
  // looks like one.
  files::write_string_atomic("data/sub/a.txt.999999.0.afh-tmp", "stale");
  files::write_string_atomic("data/sub/keep.tmp", "mine");
  std::printf("pid=%ld/%ld swept=%d kept=%d\n",
              files::temp_writer_pid("a.txt.999999.0"),
              files::temp_writer_pid("a.txt"),
              files::sweep_temp_files("data"),
              fs::exists("data/sub/keep.tmp"));

  // The platform half that was always in files.cpp, under test roots so
  // nothing here writes to a real save folder.
  files::TestRoots roots;
  files::ProvidesResourcePaths paths("compiled_files_check", "resources");
  paths.resource_folder_path = fs::absolute("data/resources");
  files::write_string_atomic("data/resources/fonts/a.ttf", "a");
  files::write_string_atomic("data/resources/fonts/b.ttf", "b");
  std::vector<std::string> found;
  paths.for_resources_in_group(
      "fonts", [&](std::string stem, std::string, std::string ext) {
        found.push_back(stem + ext);
      });
  std::sort(found.begin(), found.end());
  const auto reveal = files::reveal_command(fs::absolute("data"));
  std::printf("roots save=%d config=%d resource=%s found=%zu reveal=%d "
              "ensure=%d exe=%d documents=%d dropped=%d\n",
              paths.save_folder_path == roots.save,
              paths.config_folder_path == roots.config,
              paths.get_resource_path("fonts", "a.ttf")
                  .filename()
                  .string()
                  .c_str(),
              found.size(), reveal.has_value() && !reveal->empty(),
              paths.ensure_directory_exists("data/made"),
              !files::get_executable_dir().empty(),
              !files::get_documents_path().empty(),
              files::is_file_dropped());
  for (const auto &name : found)
    std::printf("  resource %s\n", name.c_str());
  std::printf("sizeof paths %zu roots %zu\n",
              sizeof(files::ProvidesResourcePaths), sizeof(files::TestRoots));
  return 0;
}
'''

CONFIG = """
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 33
"""

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_COMMON_FLAGS := -I$(AH_ROOT) -isystem $(AH_ROOT)/vendor -isystem {brew} -DFMT_HEADER_ONLY
AH_LIB_GROUPS := {groups}
CXX := {cxx}
all: game
include $(AH_ROOT)/tools/afterhours_lib.mk
game.o: main.cpp
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@
game: game.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)
\t$(CXX) $^ -o $@
-include game.o.d
"""

# A unit that only loads a theme, for the dependency list. The theme
# game includes files.h on purpose to register a callback, so it cannot
# be the unit that proves ui.h stopped dragging it in.
PROBE = '''
#include <string>
#include "src/plugins/ui.h"
std::string theme_text() {
  afterhours::ui::Theme theme;
  return afterhours::ui::theme_io::to_string(theme);
}
'''


def check(ok, what, detail=""):
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok:
        failures.append(what)
        if detail:
            print(detail[-6000:])


def run(args, cwd=None):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True)


def symbols(obj):
    undefined, defined = set(), set()
    for line in run(["nm", str(obj)]).stdout.splitlines():
        parts = line.split()
        if len(parts) < 2:
            continue
        kind, name = parts[-2], parts[-1]
        (undefined if kind == "U" else defined).add(name)
    return undefined, defined


def game(work, name, source, groups, header_only_units, bodies, args):
    work.mkdir(parents=True)
    (work / "main.cpp").write_text(source)
    (work / "afterhours_config.h").write_text(CONFIG)
    (work / "Makefile").write_text(MAKEFILE.format(
        root=ROOT, cxx=args.cxx, brew=args.brew_include, groups=groups))

    built = run(["make", "-j2"], cwd=work)
    check(built.returncode == 0,
          f"{name}: the glue builds {groups}, and the game links",
          built.stdout + built.stderr)
    if built.returncode != 0:
        return
    members = run(["ar", "t",
                   str(work / "build/afterhours/libafterhours.a")]).stdout
    print(f"    {name} archive: {' '.join(members.split())}")
    if name == "theme":
        check("theme_io" in members and "file_io" in members and
              "plugins/files" not in members and
              "files.cpp" not in members,
              "theme: no files unit in a UI game's archive", members)
    again = run(["make", "-j2"], cwd=work)
    check(again.returncode == 0 and " -c " not in again.stdout,
          f"{name}: a second make compiles nothing",
          again.stdout + again.stderr)

    common = [args.cxx, "-std=c++20", "-O0", "-g", "-I", str(ROOT),
              "-isystem", str(ROOT / "vendor"),
              "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
              "-I", str(work),
              '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
    plain_obj = run(common + ["-c", str(work / "main.cpp"),
                              "-o", str(work / "plain.o")])
    objects, ok, detail = [str(work / "plain.o")], plain_obj.returncode == 0, \
        plain_obj.stderr
    for unit in header_only_units:
        out = work / (Path(unit).stem + "_plain.o")
        built_unit = run(common + ["-c", str(ROOT / unit), "-o", str(out)])
        ok = ok and built_unit.returncode == 0
        detail += built_unit.stderr
        objects.append(str(out))
    plain_exe = run([args.cxx] + objects +
                    ["-o", str(work / "game_header_only")]) if ok else None
    check(ok and plain_exe.returncode == 0,
          f"{name}: the same source builds header-only"
          + ("" if header_only_units else " with nothing to link"),
          detail + (plain_exe.stderr if plain_exe else ""))
    if not ok or plain_exe.returncode != 0:
        return

    compiled = run([str(work / "game")], cwd=work)
    plain = run([str(work / "game_header_only")], cwd=work)
    check(compiled.returncode == 0 and plain.returncode == 0 and
          compiled.stdout == plain.stdout and "sizeof" in compiled.stdout,
          f"{name}: compiled and header-only answer byte for byte the same",
          compiled.stdout + "---\n" + plain.stdout + compiled.stderr[-2000:])
    print("".join(f"    {name} " + line
                  for line in compiled.stdout.splitlines(True)))

    undefined, defined = symbols(work / "game.o")
    _, plain_defined = symbols(work / "plain.o")
    check(all(any(b in n for n in undefined) for b in bodies) and
          not any(b in n for b in bodies for n in defined
                  if not n.startswith("l_")),
          f"{name}: the compiled game object references the bodies, "
          "defines none of them",
          "\n".join(sorted(n for n in defined if any(b in n for b in bodies))))
    check(any(b in n for b in bodies for n in plain_defined),
          f"{name}: the header-only object still carries them")
    return compiled.stdout


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--brew-include", default="/opt/homebrew/include")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="afterhours-files-") as tmp:
        work = Path(tmp)
        theme = game(work / "theme", "theme", THEME, "core ui", [],
                     ("8theme_io9read_into", "8theme_io9to_string",
                      "14HotReloadTheme4once", "7file_io19write_string_atomic"),
                     args)
        check(theme is not None and "packed primary=#FF0000FF" in theme and
              "hot primary=#00FF00FF" in theme,
              "theme: the pack served it and the edit landed", theme or "")
        files = game(work / "files", "files", FILES, "core files",
                     ["src/plugins/files.cpp"],
                     ("5files16write_file_group", "5files18recover_file_group",
                      "5files16sweep_temp_files", "5files16resolve_confined",
                      "7file_io19write_string_atomic"),
                     args)
        check(files is not None and "recovered=1" in files and
              "corrupt=2" in files,
              "files: the journal replayed and the rubbish was refused",
              files or "")

        # ui.h's dependency list, compiled: the claim is about what a UI
        # unit parses, and a link cannot see it.
        (work / "probe.cpp").write_text(PROBE)
        (work / "afterhours_config.h").write_text(CONFIG)
        probe = run([args.cxx, "-std=c++20", "-O0", "-DAH_COMPILED=1",
                     "-I", str(ROOT), "-isystem", str(ROOT / "vendor"),
                     "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
                     "-I", str(work),
                     '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
                     "-MD", "-MF", str(work / "probe.d"),
                     "-c", str(work / "probe.cpp"),
                     "-o", str(work / "probe.o")])
        deps = (work / "probe.d").read_text() if probe.returncode == 0 else ""
        gone = ("plugins/files.h", "file_io.h", "file_io_impl.h",
                "files_impl.h", "theme_io_impl.h")
        check(probe.returncode == 0 and not any(g in deps for g in gone),
              "ui.h compiled parses no files plugin, seam or theme bodies",
              probe.stderr + "\n".join(g for g in gone if g in deps))

    if failures:
        print(f"compiled files: {len(failures)} failure(s)")
        return 1
    print("compiled files: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

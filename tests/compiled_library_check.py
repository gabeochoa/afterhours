#!/usr/bin/env python3
"""Build one game both ways and hold the library to the same answers.

The game is written into a temp directory and built through
tools/afterhours_lib.mk exactly as a downstream game would: its own
afterhours_config.h, library objects at -O2 -gline-tables-only, its own
unit at -O0. Then the same source is built header-only and the output is
compared byte for byte. compiled_library_test.cpp runs this in the suite.

    python3 tests/compiled_library_check.py [--cxx clang++] [--zig]

--zig also builds the same game through tools/afterhours_lib.zig. It is
not in the suite because CI has no Zig, and a test that skips itself
where it matters is worse than one you run on purpose.
"""

import argparse
import os
import platform
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

# Every body the library holds today, called for real. A subsystem that
# moves should add its own line here or in its own test: compiling is not
# the failure a move invites, an unlinked body is.
MAIN = r'''
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "src/compression.h"
#include "src/core/hash.h"
#include "src/local_time.h"
#include "src/plugins/color.h"

using namespace afterhours;

int main() {
  const Color colour = *colors::parse_hex("#336699");
  const colors::HSV hsv = colors::to_hsv(colour);
  std::printf("hex %s %s 36c=%s bad=%d\n",
              colors::to_hex_string(colour).c_str(),
              colors::to_hex_string(colour, true).c_str(),
              colors::to_hex_string(*colors::parse_hex("36C")).c_str(),
              colors::parse_hex("nope!").has_value());
  std::printf("hsv %.2f %.4f %.4f back=%s\n", hsv.h, hsv.s, hsv.v,
              colors::to_hex_string(colors::from_hsv(hsv)).c_str());
  std::printf("luminance %.6f linear %.6f light=%d dark=%d hover=%s\n",
              colors::luminance(colour),
              colors::linearize_srgb_component(128), colors::is_light(colour),
              colors::is_dark(colour),
              colors::to_hex_string(colors::hover_variant(colour)).c_str());
  std::printf("contrast %.4f wcag=%d aa=%d aaa=%d text=%s %s\n",
              colors::contrast_ratio(colors::UI_WHITE, colour),
              static_cast<int>(colors::wcag_compliance(colors::UI_WHITE, colour)),
              colors::meets_wcag_aa(colors::UI_WHITE, colour),
              colors::meets_wcag_aaa(colors::UI_WHITE, colour),
              colors::to_hex_string(colors::auto_text_color(colour)).c_str(),
              colors::to_hex_string(colors::auto_text_color(
                                        colour, colors::UI_WHITE,
                                        colors::UI_BLACK))
                  .c_str());
  std::printf("ensure %s shade %s weight %d brightness %.4f mix %s\n",
              colors::to_hex_string(
                  colors::ensure_contrast(colour, colors::UI_BLACK))
                  .c_str(),
              colors::to_hex_string(colors::contrasting_shade(colour)).c_str(),
              static_cast<int>(
                  colors::suggested_font_weight(colors::UI_WHITE, colour)),
              colors::brightness(colour),
              colors::to_hex_string(colors::mix(colour, colors::UI_WHITE))
                  .c_str());

  // Stored blocks of our own, and a dynamic-Huffman zlib stream written by
  // zlib, so the inflater is tested against something that is not us.
  std::vector<std::uint8_t> data;
  for (int i = 0; i < 70000; i++)
    data.push_back(static_cast<std::uint8_t>(i * 31 + i / 7));
  const auto stored = compress_data(data);
  const auto round_trip = decompress_data(stored);
  static constexpr std::uint8_t zlib_stream[] = {
      120, 218, 75, 76, 43, 73, 45, 202, 200, 47, 45, 42, 86, 72, 206, 207,
      45, 200, 204, 73, 77, 81, 200, 201, 76, 42, 74, 44, 170, 84, 72, 28,
      6, 114, 0, 115, 58, 87, 41};
  const auto inflated = decompress_data(zlib_stream);
  std::printf("deflate stored=%zu round=%d zlib=%zu corrupt=%d empty=%d\n",
              stored.size(), round_trip && *round_trip == data,
              inflated ? inflated->size() : 0,
              decompress_data(std::vector<std::uint8_t>{9, 9, 9}).has_value(),
              decompress_data(compress_data({}))->size() == 0);
  std::printf("zlib text %.*s\n", 28,
              reinterpret_cast<const char *>(inflated->data()));
  std::printf("hash %llu %llu\n",
              static_cast<unsigned long long>(core_hash(data)),
              static_cast<unsigned long long>(core_hash({})));

  const auto when = to_local_time(std::chrono::system_clock::from_time_t(
      1700000000));
  std::printf("local %04d-%02d-%02d %02d:%02d:%02d %.*s %.*s now=%d\n",
              when->year, when->month, when->day, when->hour, when->minute,
              when->second, static_cast<int>(when->weekday_name().size()),
              when->weekday_name().data(),
              static_cast<int>(when->month_name().size()),
              when->month_name().data(), local_time_now().has_value());
  return 0;
}
'''

CONFIG = """
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 28
"""

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_COMMON_FLAGS := -I$(AH_ROOT) -isystem $(AH_ROOT)/vendor
CXX := {cxx}
all: game
include $(AH_ROOT)/tools/afterhours_lib.mk
game.o: main.cpp
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@
game: game.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)
\t$(CXX) $^ -o $@
-include game.o.d
"""


def check(ok, what, detail=""):
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok:
        failures.append(what)
        if detail:
            print(detail[-4000:])


def run(args, cwd=None, env=None):
    return subprocess.run(args, cwd=cwd, env=env, capture_output=True,
                          text=True)


def game_output(exe):
    env = {**os.environ, "TZ": "UTC0"}
    return run([str(exe)], env=env)


def write_game(work, cxx):
    (work / "main.cpp").write_text(MAIN)
    (work / "afterhours_config.h").write_text(CONFIG)
    (work / "Makefile").write_text(MAKEFILE.format(root=ROOT, cxx=cxx))


def make_game(work, cxx):
    write_game(work, cxx)
    built = run(["make", "-j2"], cwd=work)
    check(built.returncode == 0, "the glue builds the library and the game",
          built.stdout + built.stderr)

    library_lines = [line for line in built.stdout.splitlines()
                     if "/obj/src/lib/" in line and " -c " in line]
    # Counted from the manifest, not written here: a subsystem that moves
    # adds a line there and should not have to find this number too. A .mm
    # unit is skipped where the target is not Apple, as the glue does.
    listed = [line.split()[1] for line in
              (ROOT / "tools/afterhours_lib_sources.txt").read_text().splitlines()
              if len(line.split()) == 2 and not line.startswith("#")]
    expected = [source for source in listed if source.startswith("src/lib/")
                and (platform.system() == "Darwin"
                     or not source.endswith(".mm"))]
    check(len(library_lines) == len(expected) and
          all("-O2 -gline-tables-only" in line for line in library_lines),
          "every library object is -O2 -gline-tables-only",
          built.stdout)
    game_lines = [line for line in built.stdout.splitlines()
                  if " -c main.cpp" in line]
    check(len(game_lines) == 1 and "-O0" in game_lines[0] and
          "-O2" not in game_lines[0],
          "the game unit stays -O0", built.stdout)
    archive = work / "build/afterhours/libafterhours.a"
    members = run(["ar", "t", str(archive)]).stdout
    check(all(name in members for name in
              ("config_fingerprint", "color", "compression", "hash",
               "local_time")) and "config_check" not in members,
          "the archive holds the units and not the game-side check", members)

    again = run(["make", "-j2"], cwd=work)
    check(again.returncode == 0 and " -c " not in again.stdout,
          "a second make compiles nothing", again.stdout + again.stderr)

    compiled = game_output(work / "game")

    # Same source, same config, no AH_COMPILED and nothing to link.
    header_only = run([
        cxx, "-std=c++20", "-O0", "-g", "-I", str(ROOT),
        "-isystem", str(ROOT / "vendor"), "-I", str(work),
        '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
        str(work / "main.cpp"), "-o", str(work / "game_header_only"),
    ])
    plain = game_output(work / "game_header_only")
    check(header_only.returncode == 0 and compiled.returncode == 0 and
          compiled.stdout == plain.stdout and "deflate" in compiled.stdout,
          "compiled and header-only answer byte for byte the same",
          header_only.stderr + compiled.stdout + "---\n" + plain.stdout)
    print("".join("    " + line for line in compiled.stdout.splitlines(True)))

    # Editing the config must rebuild both sides rather than leave an
    # archive the fingerprint then refuses.
    (work / "afterhours_config.h").write_text(
        CONFIG.replace("192", "200"))
    rebuilt = run(["make", "-j2"], cwd=work)
    check(rebuilt.returncode == 0 and "config_fingerprint" in rebuilt.stdout
          and game_output(work / "game").stdout == compiled.stdout,
          "a config edit rebuilds the library instead of stranding it",
          rebuilt.stdout + rebuilt.stderr)

    unknown = run(["make", "AH_LIB_GROUPS=nope"], cwd=work)
    check(unknown.returncode != 0 and "nope" in unknown.stdout + unknown.stderr,
          "an unknown group is named, not ignored",
          unknown.stdout + unknown.stderr)
    core = run(["make", "AH_LIB_GROUPS=ui"], cwd=work)
    check(core.returncode != 0,
          "leaving core out is refused", core.stdout + core.stderr)

    # C units and the Objective-C++ skip, as a dry run: no subsystem has
    # either yet, and the glue should not be the thing that discovers it
    # cannot when one does.
    manifest = work / "sources.txt"
    manifest.write_text(
        "core src/lib/config_fingerprint.cpp\n"
        "files vendor/yyjson/yyjson.c\n"
        "backend src/lib/not_yet_written.mm\n")
    dry = run(["make", "-n", f"AH_LIB_MANIFEST={manifest}",
               "AH_BUILD_DIR=build/dry", "AH_TARGET_OS=Linux",
               "afterhours-lib"], cwd=work)
    check(dry.returncode == 0 and "yyjson.c.o" in dry.stdout and
          "-std=c99" in dry.stdout and "not_yet_written" not in dry.stdout,
          "a C unit gets C flags and a .mm unit is skipped off Apple",
          dry.stdout + dry.stderr)
    return compiled.stdout


def zig_game(work, expected):
    if not shutil.which("zig"):
        check(False, "zig is on the path")
        return
    (work / "vendor").mkdir(parents=True, exist_ok=True)
    (work / "vendor/afterhours").symlink_to(ROOT)
    (work / "afterhours_config.h").write_text(CONFIG)
    # The same game, spelled the way a vendoring game includes it.
    (work / "main.cpp").write_text(
        MAIN.replace('"src/', '<afterhours/src/').replace('.h"', '.h>'))
    (work / "build.zig").write_text('''
const std = @import("std");
const afterhours = @import("vendor/afterhours/tools/afterhours_lib.zig");

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});
    const options: afterhours.Options = .{
        .root = "vendor/afterhours",
        .target = target,
        .optimize = optimize,
        .config = "afterhours_config.h",
        .include_dirs = &.{"vendor"},
        .system_include_dirs = &.{"vendor/afterhours/vendor"},
    };
    const exe = b.addExecutable(.{
        .name = "game",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libcpp = true,
        }),
    });
    exe.root_module.addCSourceFile(.{
        .file = b.path("main.cpp"),
        .flags = &.{"-std=c++20"},
    });
    afterhours.configureGame(b, exe.root_module, afterhours.addLibrary(b, options), options);
    b.installArtifact(exe);
}
''')
    built = run(["zig", "build"], cwd=work)
    out = game_output(work / "zig-out/bin/game") \
        if built.returncode == 0 else built
    check(built.returncode == 0 and out.stdout == expected,
          "the Zig helper builds the same game with the same answers",
          built.stdout + built.stderr + out.stdout)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--zig", action="store_true")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="afterhours-library-") as tmp:
        work = Path(tmp)
        (work / "make").mkdir()
        expected = make_game(work / "make", args.cxx)
        if args.zig:
            (work / "zig").mkdir()
            zig_game(work / "zig", expected)

    if failures:
        print(f"compiled library: {len(failures)} failure(s)")
        return 1
    print("compiled library: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

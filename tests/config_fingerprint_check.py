#!/usr/bin/env python3
"""Prove the compiled-mode config contract by compiling real units.

A link failure cannot be asserted from inside a binary that had to link
first, so this drives the compiler in a temp directory:
config_fingerprint_test.cpp runs it in the suite, and it stands alone for
anyone changing src/config.h or src/config_fingerprint.h.

    python3 tests/config_fingerprint_check.py [--cxx clang++]
        [--raylib-include /path/to/raylib/include]

Covered: AH_DEF in both modes, a user config reaching layout and a
replaced logger, a matching archive linking, and one axis at a time
changed on the game side failing to link. Compiler and raylib version
cannot be changed by a flag here, so the standard is changed for real and
the undefined symbol is checked for the compiler, standard library and
raylib axes.
"""

import argparse
import os
import platform
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Every axis label, checked against a real undefined symbol so an axis
# dropped from the alias in config_fingerprint.h is a failure here rather
# than a stale archive that links.
AXES = [
    "compiled_abi_version", "config_id", "backend", "max_components",
    "max_entity_tags", "entity_alloc_debug", "skip_query_modifications",
    "random_enabled", "single_collection", "single_render_pass", "e2e",
    "mcp", "profiling", "debug_text_overflow", "macos_gestures", "logging",
    "replace_validate", "input_validation", "settings_output",
    "custom_json_type", "sprite_size_px", "font_atlas_size",
    "sg_pipeline_pool_size", "default_text_inset_bits", "min_font_size_bits",
    "host_vector2", "host_vector3", "host_vector4", "host_matrix",
    "host_rectangle", "host_texture", "host_color", "host_font",
    "host_bounding_box", "host_mesh", "raylib_version", "compiler",
    "compiler_version", "stdlib", "stdlib_version", "cxx_standard",
    "target_os", "pointer_bits", "exceptions", "rtti", "ndebug",
    "address_sanitizer",
]

failures = []


def check(ok, what, detail=""):
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok:
        failures.append(what)
        if detail:
            print(detail[-3000:])


class Build:
    def __init__(self, cxx, work):
        self.cxx = cxx
        self.work = work
        self.base = [
            cxx, "-std=c++20", "-Wall", "-Wextra",
            "-I", str(ROOT), "-isystem", str(ROOT / "vendor"),
        ]

    def write(self, name, text):
        path = self.work / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path

    def run(self, args):
        return subprocess.run(args, capture_output=True, text=True)

    def compile(self, source, out, flags=()):
        return self.run([*self.base, *flags, "-c", str(source), "-o", str(out)])

    def link(self, out, inputs, flags=()):
        # Dead stripping is the case an uncalled check function loses, so
        # ask for it where the linker spells it this way.
        strip = ["-Wl,-dead_strip"] if platform.system() == "Darwin" else []
        return self.run([*self.base, *flags, *strip,
                         *[str(i) for i in inputs], "-o", str(out)])


def probe(build):
    fixture = ROOT / "tests" / "fixtures" / "compiled_probe"
    main = build.write("probe_main.cpp", f'''
#include "{fixture}/probe.h"
#include <cstdio>
int other();
int main() {{
  compiled_probe::Counter counter;
  const int total = compiled_probe::add(2, 3) + compiled_probe::scale(4) +
                    compiled_probe::shared_value + counter.bump() +
                    compiled_probe::twice(5) + other();
  std::printf("probe %d\\n", total);
  return total == 37 ? 0 : 1;
}}
''')
    other = build.write("probe_other.cpp", f'''
#include "{fixture}/probe.h"
int other() {{ return compiled_probe::scale(2, 3); }}
''')

    exe = build.work / "probe_header_only"
    result = build.link(exe, [main, other])
    ran = build.run([str(exe)]) if result.returncode == 0 else result
    check(result.returncode == 0 and ran.returncode == 0 and
          "probe 37" in ran.stdout,
          "AH_DEF module links header-only from two units",
          result.stderr + ran.stderr)

    library_unit = build.write(
        "probe_library.cpp", f'#include "{fixture}/probe_impl.h"\n')
    obj = build.work / "probe_library.o"
    result = build.compile(library_unit, obj, ["-DAH_COMPILED", "-O2"])
    archive = build.work / "libprobe.a"
    archived = build.run(["ar", "rcs", str(archive), str(obj)])
    exe = build.work / "probe_compiled"
    linked = build.link(exe, [main, other, archive], ["-DAH_COMPILED"])
    ran = build.run([str(exe)]) if linked.returncode == 0 else linked
    check(result.returncode == archived.returncode == linked.returncode == 0
          and ran.returncode == 0 and "probe 37" in ran.stdout,
          "the same module links compiled, bodies only in the archive",
          result.stderr + archived.stderr + linked.stderr + ran.stderr)

    # The point of the exercise: without the archive there is nothing to
    # fall back to, which is how we know the bodies really left the header.
    missing = build.link(build.work / "probe_missing", [main, other],
                         ["-DAH_COMPILED"])
    check(missing.returncode != 0 and "compiled_probe" in missing.stderr,
          "compiled mode without the archive does not link", missing.stderr)


def fingerprint_object(build, name, flags):
    obj = build.work / name
    result = build.compile(ROOT / "src" / "lib" / "config_fingerprint.cpp",
                           obj, flags)
    check(result.returncode == 0, f"fingerprint unit builds ({name})",
          result.stderr)
    return obj


def user_config(build):
    config_dir = build.work / "game"
    config_dir.mkdir(exist_ok=True)
    (config_dir / "afterhours_config.h").write_text("""
// One game's choices, in the one file it owns.
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_MAX_ENTITY_TAGS 32
#define AFTER_HOURS_CONFIG_ID 41
""")
    flags = ["-DAH_COMPILED", '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
             "-I", str(config_dir)]
    library = fingerprint_object(build, "fingerprint_game.o", flags)

    # ah.h alone: no host types, so this unit has no anchor of its own and
    # the game-side check unit is what carries the reference.
    main = build.write("ecs_only_main.cpp", """
#include "ah.h"
static_assert(afterhours::max_num_components == 192);
static_assert(AFTER_HOURS_MAX_ENTITY_TAGS == 32);
int main() { return 0; }
""")
    check_obj = build.work / "config_check.o"
    made = build.compile(ROOT / "src" / "lib" / "config_check.cpp",
                         check_obj, flags)
    exe = build.work / "ecs_only"
    linked = build.link(exe, [main, check_obj, library], flags)
    check(made.returncode == 0 and linked.returncode == 0 and
          build.run([str(exe)]).returncode == 0,
          "user config reaches layout, and the check unit covers ah.h alone",
          made.stderr + linked.stderr)

    # The same game against the default archive: 192 components is exactly
    # the downstream case that must never link silently.
    default = fingerprint_object(
        build, "fingerprint_default.o",
        ["-DAH_COMPILED", "-DAFTER_HOURS_USE_NONE"])
    stale = build.link(build.work / "ecs_only_stale",
                       [main, check_obj, default], flags)
    check(stale.returncode != 0 and "max_components" in stale.stderr,
          "a 192-component game does not link a 256-component archive",
          stale.stderr)
    return default


def replaced_logging(build):
    config_dir = build.work / "replaced"
    config_dir.mkdir(exist_ok=True)
    (config_dir / "afterhours_config.h").write_text("""
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_REPLACE_LOGGING
#define AFTER_HOURS_CONFIG_ID 42
#define log_trace(...) do {} while (0)
#define log_info(...) do {} while (0)
#define log_warn(...) do {} while (0)
#define log_error(...) do {} while (0)
#define log_once_per(duration, level, ...) do {} while (0)
""")
    flags = ["-DAH_COMPILED", '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
             "-I", str(config_dir)]
    library = fingerprint_object(build, "fingerprint_replaced.o", flags)
    main = build.write("replaced_main.cpp", """
#include "src/developer.h"
int main() { log_info("replaced"); return 0; }
""")
    linked = build.link(build.work / "replaced_exe", [main, library], flags)
    check(linked.returncode == 0,
          "a replaced logger in the user config is seen inside the library",
          linked.stderr)


def mismatches(build, library, raylib_include):
    main = build.write("game_main.cpp", """
#include "src/developer.h"
int main() { return 0; }
""")
    base = ["-DAH_COMPILED", "-DAFTER_HOURS_USE_NONE"]

    exe = build.work / "matching"
    linked = build.link(exe, [main, library], base)
    check(linked.returncode == 0 and build.run([str(exe)]).returncode == 0,
          "a matching config links and runs", linked.stderr)

    cases = [
        ("component limit", ["-DAFTER_HOURS_MAX_COMPONENTS=192"],
         "max_components"),
        ("entity tags", ["-DAFTER_HOURS_MAX_ENTITY_TAGS=32"],
         "max_entity_tags"),
        ("E2E", ["-DAFTER_HOURS_ENABLE_E2E_TESTING"], "e2e"),
        ("profiling", ["-DAFTERHOURS_ENABLE_PROFILING=1"], "profiling"),
        ("single collection", ["-DAFTER_HOURS_UI_SINGLE_COLLECTION"],
         "single_collection"),
        ("lean logging", ["-DAFTER_HOURS_LEAN_LOGGING"], "logging"),
        ("NDEBUG", ["-DNDEBUG"], "ndebug"),
        ("font atlas", ["-DAFTERHOURS_FONT_ATLAS_SIZE=4096"],
         "font_atlas_size"),
        ("C++ standard", ["-std=c++23"], "cxx_standard"),
    ]
    # Independent compiles of the same unit, and the suite runs binaries
    # one at a time, so this is where the wall time goes.
    def attempt(case):
        what, flags, axis = case
        return what, axis, build.link(build.work / ("bad_" + axis),
                                      [main, library], [*base, *flags])

    with ThreadPoolExecutor(max_workers=4) as pool:
        results = list(pool.map(attempt, cases))
    symbol = results[0][2].stderr
    for what, axis, result in results:
        check(result.returncode != 0 and "config_fingerprint" in result.stderr
              and axis in result.stderr,
              f"changed {what} does not link", result.stderr)

    missing_axes = [a for a in AXES if a not in symbol]
    check(not missing_axes, "the undefined symbol labels every axis",
          f"missing {missing_axes}\n{symbol}")

    backend = build.link(build.work / "bad_backend", [main, library],
                         ["-DAH_COMPILED", "-DAFTER_HOURS_USE_PSX"])
    check(backend.returncode != 0 and "backend" in backend.stderr,
          "changed backend does not link", backend.stderr)

    host_dir = build.work / "host"
    host_dir.mkdir(exist_ok=True)
    (host_dir / "afterhours_config.h").write_text("""
#define AFTER_HOURS_USE_NONE
namespace game {
struct Vec2 { float x; float y; float z; };
}
#define Vector2Type game::Vec2
""")
    host = build.link(
        build.work / "bad_host", [main, library],
        ["-DAH_COMPILED", '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
         "-I", str(host_dir)])
    check(host.returncode != 0 and "host_vector2" in host.stderr,
          "a bigger host Vector2 does not link", host.stderr)

    # One rogue unit beside a matching one. This is why the anchor is per
    # unit and internal: a check unit alone would pass this build.
    rogue = build.write("rogue.cpp", """
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "src/developer.h"
int rogue() { return 1; }
""")
    result = build.link(build.work / "bad_rogue", [main, rogue, library], base)
    check(result.returncode != 0 and "config_fingerprint" in result.stderr,
          "one unit with a rogue define does not link, dead strip and all",
          result.stderr)

    if raylib_include and (Path(raylib_include) / "raylib.h").exists():
        result = build.link(
            build.work / "bad_raylib", [main, library],
            ["-DAH_COMPILED", "-DAFTER_HOURS_USE_RAYLIB",
             "-I", raylib_include])
        check(result.returncode != 0 and "raylib_version" in result.stderr
              and "host_font" in result.stderr,
              "raylib headers do not link a none archive", result.stderr)
    else:
        print("  skip raylib case (no --raylib-include with raylib.h)")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--raylib-include", default="")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="afterhours-config-") as tmp:
        build = Build(args.cxx, Path(tmp))
        probe(build)
        library = user_config(build)
        replaced_logging(build)
        mismatches(build, library, args.raylib_include)

    if failures:
        print(f"config fingerprint: {len(failures)} failure(s)")
        return 1
    print("config fingerprint: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

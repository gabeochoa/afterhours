#!/usr/bin/env python3
"""Real JSON/settings/MCP suites both modes."""

import argparse
import os
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
from compiled_library_check import check, failures, run

CONFIG = """
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_ENABLE_MCP
#define AFTERHOURS_SETTINGS_OUTPUT_JSON
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 34
"""

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_COMMON_FLAGS := -I$(AH_ROOT) -isystem include -isystem $(AH_ROOT)/vendor -isystem {brew} -DFMT_HEADER_ONLY
AH_LIB_GROUPS := core files
CXX := {cxx}
CC := {cc}
SUITES := json_test settings_comment_test mcp_server_test
all: $(SUITES)
include $(AH_ROOT)/tools/afterhours_lib.mk
%.o: $(AH_ROOT)/tests/%.cpp
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@
$(SUITES): %: %.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)
\t$(CXX) $^ -o $@
"""

PROBE = '''
#include <string>
#include "src/plugins/json.h"
std::string round_trip(const std::string &text) {
  return afterhours::Json::parse(text).dump(2);
}
'''




def symbols(obj):
    undefined, defined = set(), set()
    for line in run(["nm", str(obj)]).stdout.splitlines():
        parts = line.split()
        if len(parts) < 2:
            continue
        kind, name = parts[-2], parts[-1]
        (undefined if kind == "U" else defined).add(name)
    return undefined, defined


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    parser.add_argument("--brew-include", default="/opt/homebrew/include")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="afterhours-json-") as tmp:
        work = Path(tmp)
        (work / "include").mkdir()
        (work / "include/afterhours").symlink_to(ROOT)
        (work / "afterhours_config.h").write_text(CONFIG)
        (work / "Makefile").write_text(MAKEFILE.format(
            root=ROOT, cxx=args.cxx, cc=args.cc, brew=args.brew_include))

        built = run(["make", "-j2"], cwd=work)
        check(built.returncode == 0,
              "the glue builds core and files, and the game links",
              built.stdout + built.stderr)
        if built.returncode != 0:
            return 1
        members = run(["ar", "t",
                       str(work / "build/afterhours/libafterhours.a")]).stdout
        check(all(name in members for name in
                  ("json.cpp.o", "settings_json_preserve.cpp.o", "yyjson.c.o")),
              "yyjson.c is in the same group as the bodies that call it",
              members)
        yyjson_lines = [line for line in built.stdout.splitlines()
                        if "yyjson.c.o" in line and " -c " in line]
        check(len(yyjson_lines) == 1 and "-std=c99" in yyjson_lines[0],
              "and it is compiled as C", built.stdout)
        common = [args.cxx, "-std=c++20", "-O0", "-g", "-I", str(ROOT),
                  "-isystem", str(work / "include"),
                  "-isystem", str(ROOT / "vendor"),
                  "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
                  "-I", str(work),
                  '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
        yyjson = run([args.cc, "-std=c99", "-O0", "-c",
                      str(ROOT / "vendor/yyjson/yyjson.c"),
                      "-o", str(work / "yyjson.o")])
        suites = ("json_test", "settings_comment_test", "mcp_server_test")
        ok, detail = yyjson.returncode == 0, yyjson.stderr
        for name in suites:
            obj = run(common + ["-c", str(ROOT / f"tests/{name}.cpp"),
                                "-o", str(work / f"{name}_plain.o")])
            exe = run([args.cxx, str(work / f"{name}_plain.o"),
                       str(work / "yyjson.o"),
                       "-o", str(work / f"{name}_header_only")]) \
                if obj.returncode == 0 else None
            ok = ok and obj.returncode == 0 and exe.returncode == 0
            detail += obj.stderr + (exe.stderr if exe else "")
        check(ok, "the suites build header-only with yyjson.c, as before", detail)
        if not ok:
            return 1
        for name in suites:
            compiled = run([str(work / name)], cwd=work)
            plain = run([str(work / f"{name}_header_only")], cwd=work)
            check(compiled.returncode == 0 and plain.returncode == 0 and
                  compiled.stdout == plain.stdout,
                  f"{name}: compiled and header-only agree",
                  compiled.stdout + compiled.stderr + "---\n" + plain.stdout)
        undefined, defined, plain_defined = set(), set(), set()
        for name in suites:
            u, d = symbols(work / f"{name}.o")
            undefined |= u; defined |= d
            plain_defined |= symbols(work / f"{name}_plain.o")[1]
        bodies = ("4Json4dump", "4Json10parse_impl", "8iterator7advance",
                  "17settings_preserve6splice", "4Json5erase")
        check(all(any(b in n for n in undefined) for b in bodies) and
              not any(b in n for b in bodies for n in defined
                      if not n.startswith("l_")),
              "compiled suites reference the bodies, define none",
              "\n".join(sorted(n for n in defined if "Json" in n))[:3000])
        check(any(b in n for b in bodies for n in plain_defined),
              "the header-only objects still carry them")

        (work / "probe.cpp").write_text(PROBE)
        probe = run([args.cxx, "-std=c++20", "-O0", "-DAH_COMPILED=1",
                     "-I", str(ROOT), "-isystem", str(ROOT / "vendor"),
                     "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
                     "-I", str(work),
                     '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
                     "-MD", "-MF", str(work / "probe.d"),
                     "-c", str(work / "probe.cpp"),
                     "-o", str(work / "probe.o")])
        deps = (work / "probe.d").read_text() if probe.returncode == 0 else ""
        # Exact basenames: iosfwd headers say sstream in names.
        names = {Path(token).name for token in deps.replace("\\", " ").split()}
        gone = ("yyjson.h", "json_impl.h", "settings_json_preserve_impl.h",
                "sstream", "istream", "ostream")
        check(probe.returncode == 0 and not any(g in names for g in gone),
              "a compiled JSON unit parses no yyjson and no streams",
              probe.stderr + "\n".join(g for g in gone if g in names))

    if failures:
        print(f"compiled json: {len(failures)} failure(s)")
        return 1
    print("compiled json: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

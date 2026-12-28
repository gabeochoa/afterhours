#!/usr/bin/env python3
"""Build the UI suites both ways and require the same answers.

tests/compiled_library_check.py proves the glue on core bodies a game can
call without a UI. This is the UI half: the suites named below are compiled
as they are in the header-only run, and again as game units against the
static library built through tools/afterhours_lib.mk, with their own
afterhours_config.h and the library at -O2 -gline-tables-only. Output has
to match byte for byte.

The same source both times is the point. A compiled-only demo would drift
into a second, easier test, and the failure a move invites is not a body
that does not compile: it is a body nobody linked, or one that answers
differently once the enum is on the other side of a function pointer.

    python3 tests/compiled_ui_check.py [--cxx clang++] [--include DIR]
"""

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

# Suites whose bodies live in the library in compiled mode. A subsystem
# that moves adds its suite here rather than writing a second script.
SUITES = ["ui_context_core_test.cpp"]

CONFIG = """
#define AFTER_HOURS_USE_NONE 1
#define AFTER_HOURS_CONFIG_ID 39
"""

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_LIB_GROUPS := core ui
AH_COMMON_FLAGS := -isystem $(CURDIR)/include -isystem $(AH_ROOT)/vendor \\
\t{include} -DFMT_HEADER_ONLY
CXX := {cxx}
all: {targets}
include $(AH_ROOT)/tools/afterhours_lib.mk
{rules}
"""


def check(ok, what, detail=""):
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok:
        failures.append(what)
        if detail:
            print(detail[-6000:])


def run(args, cwd=None):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True)


def ui_units():
    units = []
    for line in (ROOT / "tools/afterhours_lib_sources.txt").read_text().splitlines():
        fields = line.split()
        if len(fields) == 2 and fields[0] == "ui":
            units.append(fields[1])
    return units


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--include", default="",
                        help="where fmt lives, as the tests Makefile found it")
    args = parser.parse_args()
    include = f"-isystem {args.include}" if args.include else ""

    with tempfile.TemporaryDirectory(prefix="afterhours-ui-") as tmp:
        work = Path(tmp)
        (work / "include").mkdir()
        (work / "include/afterhours").symlink_to(ROOT)
        (work / "afterhours_config.h").write_text(CONFIG)

        rules = []
        for suite in SUITES:
            stem = Path(suite).stem
            rules.append(
                f"{stem}.o: $(AH_ROOT)/tests/{suite}\n"
                "\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) "
                "$(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@\n"
                f"{stem}: {stem}.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)\n"
                "\t$(CXX) $^ -o $@\n"
                f"-include {stem}.o.d\n")
        (work / "Makefile").write_text(MAKEFILE.format(
            root=ROOT, cxx=args.cxx, include=include,
            targets=" ".join(Path(s).stem for s in SUITES),
            rules="".join(rules)))

        built = run(["make", "-j2"], cwd=work)
        check(built.returncode == 0,
              "the glue builds the UI library and the suites against it",
              built.stdout + built.stderr)
        if built.returncode != 0:
            print(f"compiled ui: {len(failures)} failure(s)")
            return 1

        members = run(["ar", "t",
                       str(work / "build/afterhours/libafterhours.a")]).stdout
        missing = [unit for unit in ui_units()
                   if Path(unit).name + ".o" not in members]
        check(ui_units() and not missing,
              f"the archive holds every ui unit ({len(ui_units())})",
              f"missing {missing}\n{members}")

        for suite in SUITES:
            stem = Path(suite).stem
            compiled = run([str(work / stem)])
            header_only = run([
                args.cxx, "-std=c++20", "-O0", "-g",
                "-isystem", str(work / "include"),
                "-isystem", str(ROOT / "vendor"),
                *([ "-isystem", args.include] if args.include else []),
                "-DFMT_HEADER_ONLY", "-I", str(work),
                '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
                str(ROOT / "tests" / suite),
                "-o", str(work / f"{stem}_header_only"),
            ])
            plain = (run([str(work / f"{stem}_header_only")])
                     if header_only.returncode == 0 else header_only)
            check(header_only.returncode == 0 and compiled.returncode == 0
                  and compiled.stdout == plain.stdout
                  and "All checks passed" in compiled.stdout,
                  f"{stem}: compiled and header-only answer the same",
                  header_only.stderr + compiled.stdout + compiled.stderr
                  + "---\n" + plain.stdout + plain.stderr)
            tail = [line for line in compiled.stdout.splitlines()
                    if "checks passed" in line]
            print("    " + " ".join(tail))

    if failures:
        print(f"compiled ui: {len(failures)} failure(s)")
        return 1
    print("compiled ui: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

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

The backend is also on the command line, as it is in tests/Makefile,
because ui_test_harness.h picks none for a unit that named no backend and
it does that before any header can read the config file.

Two backends, because colour swatches need one: the hex field is a
text_input and text_input includes graphics.h, which none has no API for.
The none library still builds every ui unit, with that one empty.

    python3 tests/compiled_ui_check.py [--cxx clang++] [--include DIR]
                                       [--raylib-prefix DIR]
"""

import argparse
import os
import platform
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

# Suites whose bodies live in the library in compiled mode. A subsystem
# that moves adds its suite here rather than writing a second script.
NONE_SUITES = ["ui_context_core_test.cpp", "imm_core_test.cpp"]
RAYLIB_SUITES = ["imm_color_core_test.cpp", "compiled_residual_test.cpp"]

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_LIB_GROUPS := core ui e2e
AH_COMMON_FLAGS := -isystem $(CURDIR)/include -isystem $(AH_ROOT)/vendor \\
\t{include} -DFMT_HEADER_ONLY
CXX := {cxx}
LDFLAGS := {ldflags}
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


def phase(work, args, name, suites, config, include, ldflags, define):
    work.mkdir()
    (work / "include").mkdir()
    (work / "include/afterhours").symlink_to(ROOT)
    (work / "afterhours_config.h").write_text(config)

    rules = []
    for suite in suites:
        stem = Path(suite).stem
        rules.append(
            f"{stem}.o: $(AH_ROOT)/tests/{suite}\n"
            "\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) "
            "$(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@\n"
            f"{stem}: {stem}.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)\n"
            "\t$(CXX) $^ $(LDFLAGS) -o $@\n"
            f"-include {stem}.o.d\n")
    (work / "Makefile").write_text(MAKEFILE.format(
        root=ROOT, cxx=args.cxx, include=f"{include} {define}", ldflags=ldflags,
        targets=" ".join(Path(s).stem for s in suites),
        rules="".join(rules)))

    built = run(["make", "-j2"], cwd=work)
    check(built.returncode == 0,
          f"{name}: the glue builds the UI library and the suites against it",
          built.stdout + built.stderr)
    if built.returncode != 0:
        return

    members = run(["ar", "t",
                   str(work / "build/afterhours/libafterhours.a")]).stdout
    missing = [unit for unit in ui_units()
               if Path(unit).name + ".o" not in members]
    check(ui_units() and not missing,
          f"{name}: the archive holds every ui unit ({len(ui_units())})",
          f"missing {missing}\n{members}")

    # The residual bodies are in the archive and not in the consumer.
    # Linking proves the first half only: a body left inline in a header
    # links perfectly well, once per screen file, which is the whole
    # cost this mode exists to remove.
    if "compiled_residual_test.cpp" in suites:
        bodies = ["modal::detail::modal_impl",
                  "modal::detail::create_prompt_content",
                  "toast::schedule", "toast::detail::layout_toasts",
                  "virtual_list_impl", "wrap_ranges_core",
                  "split_graphemes"]
        archive = run(["nm", "-C",
                       str(work / "build/afterhours/libafterhours.a")]).stdout
        consumer = run(["nm", "-C", str(work / "compiled_residual_test.o")]).stdout
        defined = [line for line in consumer.splitlines()
                   if " T " in line or " t " in line]
        for body in bodies:
            check(body in archive
                  and not any(body in line for line in defined),
                  f"{body}: in the archive, not in the consumer unit")

    for suite in suites:
        stem = Path(suite).stem
        compiled = run([str(work / stem)])
        header_only = run([
            args.cxx, "-std=c++20", "-O0", "-g",
            "-isystem", str(work / "include"),
            "-isystem", str(ROOT / "vendor"),
            *include.split(), define,
            "-DFMT_HEADER_ONLY", "-I", str(work),
            '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
            str(ROOT / "tests" / suite),
            *ldflags.split(),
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


def sokol_units(work, args, include):
    """The residual units in Hanabi's configuration, compile only.

    Sokol with e2e on is where these bodies will actually be paid for
    once, and it is also the configuration that found a real include
    bug: text reaches the sokol font helper without graphics.h. No link,
    because a sokol game brings its own implementation unit and this
    check is about the archive units, not a second app.
    """
    if platform.system() != "Darwin":
        return
    work.mkdir()
    (work / "include").mkdir()
    (work / "include/afterhours").symlink_to(ROOT)
    for unit in ["ui_text", "ui_virtual_list", "ui_toast", "ui_modal",
                 "e2e_ui_commands"]:
        built = run([
            args.cxx, "-std=c++20", "-O0", "-DAH_COMPILED=1",
            "-DAFTER_HOURS_USE_SOKOL", "-DAFTER_HOURS_ENABLE_E2E_TESTING",
            "-DFMT_HEADER_ONLY", "-isystem", str(work / "include"),
            "-isystem", str(ROOT / "vendor"), *include.split(),
            "-c", str(ROOT / f"src/lib/{unit}.cpp"),
            "-o", str(work / f"{unit}.o"),
        ])
        check(built.returncode == 0,
              f"sokol+e2e: {unit} compiles as an archive unit",
              built.stdout + built.stderr)
    symbols = run(["nm", "-C", str(work / "e2e_ui_commands.o")]).stdout
    check("register_ui_commands_core" in symbols
          and "HandleClickUICommand" in symbols,
          "sokol+e2e: the registration unit holds the command systems")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--include", default="",
                        help="where fmt lives, as the tests Makefile found it")
    parser.add_argument("--raylib-prefix", default="",
                        help="raylib, for the suites whose widgets need a "
                             "graphics backend")
    args = parser.parse_args()
    include = f"-isystem {args.include}" if args.include else ""

    with tempfile.TemporaryDirectory(prefix="afterhours-ui-") as tmp:
        work = Path(tmp)
        phase(work / "none", args, "none", NONE_SUITES,
              "\n#define AFTER_HOURS_USE_NONE 1\n"
              "#define AFTER_HOURS_CONFIG_ID 39\n",
              include, "", "-DAFTER_HOURS_USE_NONE=1")
        sokol_units(work / "sokol", args, include)
        if args.raylib_prefix:
            prefix = args.raylib_prefix
            if platform.system() == "Darwin":
                ldflags = (f"{prefix}/lib/libraylib.a -framework OpenGL "
                           "-framework CoreFoundation -framework Cocoa "
                           "-framework IOKit -framework CoreGraphics "
                           "-framework CoreVideo -framework QuartzCore "
                           "-framework CoreAudio -lobjc")
            else:
                ldflags = f"-L{prefix}/lib -lraylib -lGL -lX11 -lEGL"
            phase(work / "raylib", args, "raylib", RAYLIB_SUITES,
                  "\n#define AFTER_HOURS_USE_RAYLIB 1\n"
                  "#define AFTER_HOURS_CONFIG_ID 39\n",
                  f"{include} -I{prefix}/include", ldflags,
                  "-DAFTER_HOURS_USE_RAYLIB=1")
        else:
            # Not a skip that can pass quietly: without raylib the colour
            # bodies were never linked, which is the failure this is for.
            check(False, "raylib prefix given, for the colour suites")

    if failures:
        print(f"compiled ui: {len(failures)} failure(s)")
        return 1
    print("compiled ui: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

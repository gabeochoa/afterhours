#!/usr/bin/env python3
"""Self-contained headers and compile budgets for the headers people include.

The lite header cuts are only worth anything if they cannot silently come
back. A widget header that includes the renderer again still compiles, every
test still passes, and every screen file just gets slower. So this checks
three things a normal test cannot:

  1. Each header below compiles alone, on each backend it claims. Include
     order in an umbrella hides missing edges for years.
  2. Entry headers stay inside a closure budget: afterhours source files,
     afterhours preprocessed bytes, and named headers that must not be there
     at all. Bytes count only lines the preprocessor attributes to this
     repo, so an SDK or libc++ update does not move the number.
  3. The gate can fail. A deliberately broken header must not compile, and
     setup.h must violate the imm.h budget it exists to be heavier than.

This is the entry and lite-path surface, not all 320 headers in src/. Backend
internals and one-off plugins are compiled by the tests that use them; adding
a header here is one line when it becomes something people include directly.

Run by `make -C tests check-boundaries`, which CI already runs. Directly:

    python3 tests/header_checks.py            # everything
    python3 tests/header_checks.py --measure  # print closures, check nothing
    python3 tests/header_checks.py --jobs 8
"""

import concurrent.futures
import os
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
BACKENDS = {
    "none": "AFTER_HOURS_USE_NONE",
    "raylib": "AFTER_HOURS_USE_RAYLIB",
    "sokol": "AFTER_HOURS_USE_SOKOL",
    "psx": "AFTER_HOURS_USE_PSX",
}
ALL = tuple(BACKENDS)
WINDOWED = ("raylib", "sokol")

# (header, backends, extra defines)
HEADERS = [
    ("ah.h", ALL, ()),
    ("src/ecs.h", ALL, ()),
    ("src/clock.h", ALL, ()),
    ("src/developer.h", ALL, ()),
    ("src/drawing_helpers.h", ALL, ()),
    ("src/graphics_types.h", ALL, ()),
    ("src/host_types.h", ALL, ()),
    ("src/logging.h", ALL, ()),
    ("src/low_level_state.h", ALL, ()),
    ("src/matrix.h", ALL, ()),
    ("src/graphics.h", WINDOWED, ()),
    ("src/plugins/animation/clock.h", ALL, ()),
    ("src/plugins/autolayout.h", ALL, ()),
    ("src/plugins/input_system.h", ALL, ()),
    ("src/plugins/input_types.h", ALL, ()),
    ("src/plugins/texture_manager.h", ALL, ()),
    ("src/plugins/window_manager.h", ALL, ()),
    ("src/plugins/ui.h", ALL, ()),
    ("src/plugins/ui/component_config.h", ALL, ()),
    ("src/plugins/ui/component_init.h", ALL, ()),
    ("src/plugins/ui/components.h", ALL, ()),
    ("src/plugins/ui/context.h", ALL, ()),
    ("src/plugins/ui/debug_overlay.h", ALL, ()),
    ("src/plugins/ui/default_keymap.h", ALL, ()),
    ("src/plugins/ui/grid.h", ALL, ()),
    ("src/plugins/ui/hit_geometry.h", ALL, ()),
    ("src/plugins/ui/imm.h", ALL, ()),
    ("src/plugins/ui/imm_components.h", ALL, ()),
    ("src/plugins/ui/label_color.h", ALL, ()),
    ("src/plugins/ui/layout_inspector.h", ALL, ()),
    ("src/plugins/ui/prompt_bar.h", ALL, ()),
    ("src/plugins/ui/rendering.h", ALL, ()),
    ("src/plugins/ui/setting_row.h", ALL, ()),
    ("src/plugins/ui/setup.h", ALL, ()),
    ("src/plugins/ui/styling_defaults.h", ALL, ()),
    ("src/plugins/ui/systems.h", ALL, ()),
    ("src/plugins/ui/text_input/text_input.h", ALL, ()),
    ("src/plugins/ui/text_position.h", ALL, ()),
    ("src/plugins/ui/text_unit_motion.h", ALL, ()),
    ("src/plugins/ui/text_unit_motion_types.h", ALL, ()),
    ("src/plugins/ui/tooltip.h", ALL, ()),
    ("src/plugins/ui/utilities.h", ALL, ()),
    ("src/plugins/ui/validation_systems.h", ALL, ()),
    ("src/plugins/e2e_testing/command_handlers.h", ALL, ()),
    ("src/plugins/e2e_testing/e2e_testing.h", ALL, ()),
    ("src/plugins/e2e_testing/runner.h", ALL, ()),
    ("src/plugins/e2e_testing/runner_only.h", ALL, ()),
    ("src/plugins/e2e_testing/ui_commands.h", ALL,
     ("AFTER_HOURS_ENABLE_E2E_TESTING",)),
]

# name: header, backend, source-file ceiling, afterhours-byte ceiling,
# headers that must not be in the closure. Ceilings sit a little over the
# measured closure so ordinary edits pass and a subsystem coming back does
# not. The forbidden list is the sharp edge; raise a ceiling in the PR that
# earns it, with the before and after in the body.
BUDGETS = {
    "ah": ("ah.h", "none", 21, 110000, ()),
    "imm": ("src/plugins/ui/imm.h", "none", 108, 889000,
            ("src/plugins/ui/rendering.h", "src/plugins/ui/systems.h",
             "src/plugins/autolayout.h", "src/plugins/ui/theme_io.h",
             "src/plugins/files.h", "src/plugins/ui/utilities.h",
             "src/plugins/profiling.h")),
    "imm-raylib": ("src/plugins/ui/imm.h", "raylib", 119, 1042000,
                   ("src/plugins/ui/rendering.h", "src/plugins/ui/systems.h",
                    "src/plugins/autolayout.h", "src/plugins/ui/theme_io.h",
                    "src/plugins/files.h", "src/plugins/ui/utilities.h")),
    "setup": ("src/plugins/ui/setup.h", "none", 123, 1285000, ()),
    "context": ("src/plugins/ui/context.h", "none", 49, 313000,
                ("src/plugins/input_system.h", "src/plugins/window_manager.h",
                 "src/graphics.h")),
    "component-config": ("src/plugins/ui/component_config.h", "none", 69, 526000,
                         ("src/plugins/autolayout.h",
                          "src/plugins/animation/store.h",
                          "src/plugins/profiling.h", "src/plugins/math3d.h")),
    "text-input": ("src/plugins/ui/text_input/text_input.h", "none", 109, 836000,
                   ("src/graphics.h", "src/plugins/ui/rendering.h",
                    "src/plugins/ui.h", "src/plugins/ui/utilities.h")),
    "runner-only": ("src/plugins/e2e_testing/runner_only.h", "none", 39, 274000,
                    ("src/plugins/ui/components.h", "src/font_helper.h",
                     "src/plugins/ui/rendering.h", "src/plugins/ui.h",
                     "src/plugins/autolayout.h")),
    "ui-commands": ("src/plugins/e2e_testing/ui_commands.h", "none", 110, 1072000,
                    ("src/plugins/ui.h", "src/plugins/ui/rendering.h",
                     "src/plugins/ui/utilities.h",
                     "src/plugins/ui/imm_components.h",
                     "src/plugins/ui/theme_io.h")),
    "window-manager-raylib": ("src/plugins/window_manager.h", "raylib", 24, 134000,
                              ("src/graphics.h",
                               "src/backends/raylib/backend.h")),
}


def include_flags(work):
    brew = os.environ.get("BREW_PREFIX") or str(
        next((p for p in (pathlib.Path.home() / "homebrew",
                          pathlib.Path("/opt/homebrew")) if p.exists()),
             pathlib.Path("/opt/homebrew")))
    raylib = os.environ.get("RAYLIB_PREFIX") or brew
    link = pathlib.Path(work) / "include"
    link.mkdir(parents=True, exist_ok=True)
    target = link / "afterhours"
    if not target.exists():
        target.symlink_to(ROOT, target_is_directory=True)
    return ["-isystem", str(link), "-isystem", str(ROOT / "vendor"),
            "-isystem", f"{brew}/include", "-I", f"{raylib}/include"]


def compiler(work, backend, defines=()):
    return [os.environ.get("HEADER_CHECK_CXX", "clang++"), "-std=c++20", "-w",
            "-DFMT_HEADER_ONLY", f"-D{BACKENDS[backend]}",
            *(f"-D{d}" for d in defines), *include_flags(work),
            "-x", "c++", "-"]


def compile_snippet(work, code, backend, defines=()):
    return subprocess.run(
        [*compiler(work, backend, defines), "-fsyntax-only"],
        input=code, text=True, capture_output=True)


def check_header(work, job):
    header, backend, defines = job
    result = compile_snippet(
        work, f"#include <afterhours/{header}>\n", backend, defines)
    if result.returncode == 0:
        return None
    errors = [line for line in result.stderr.splitlines()
              if "error:" in line][:6]
    return f"{header} [{backend}] does not compile alone:\n    " + \
        "\n    ".join(errors or result.stderr.splitlines()[:6])


MARKER = re.compile(r'^# \d+ "([^"]+)"')


def closure(work, header, backend, defines=()):
    result = subprocess.run(
        [*compiler(work, backend, defines), "-E"],
        input=f"#include <afterhours/{header}>\n",
        text=True, capture_output=True)
    if result.returncode != 0:
        raise RuntimeError(f"{header} [{backend}] would not preprocess:\n"
                           + result.stderr[-2000:])
    files = set()
    ours = False
    size = 0
    for line in result.stdout.splitlines(keepends=True):
        marker = MARKER.match(line)
        if marker:
            path = pathlib.Path(marker.group(1))
            try:
                rel = path.resolve().relative_to(ROOT)
                ours = rel.parts[0] in ("src", "ah.h")
                if ours:
                    files.add(str(rel))
            except (ValueError, IndexError):
                ours = False
            continue
        if ours:
            size += len(line.encode())
    return files, size


def budget_failures(name, budget, files, size):
    header, backend, max_files, max_bytes, forbidden = budget
    failures = []
    if len(files) > max_files:
        failures.append(f"{name}: {len(files)} afterhours files, "
                        f"budget {max_files} ({header} [{backend}])")
    if size > max_bytes:
        failures.append(f"{name}: {size} afterhours preprocessed bytes, "
                        f"budget {max_bytes} ({header} [{backend}])")
    for banned in forbidden:
        if banned in files:
            failures.append(f"{name}: {banned} is back in {header} "
                            f"[{backend}]")
    return failures


def main():
    jobs = int(os.environ.get("HEADER_CHECK_JOBS", "4"))
    if "--jobs" in sys.argv:
        jobs = int(sys.argv[sys.argv.index("--jobs") + 1])
    measure = "--measure" in sys.argv
    failures = []

    with tempfile.TemporaryDirectory(prefix="afterhours-headers-") as work:
        include_flags(work)

        # The gate has to be able to go red before its green means anything.
        broken = compile_snippet(
            work, "#include <afterhours/src/clock.h>\n"
                  "int broken = afterhours::no_such_name;\n", "none")
        if broken.returncode == 0:
            failures.append("self-test: a broken header compiled")

        measured = {}
        with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
            def measure_one(item):
                name, budget = item
                return name, closure(work, budget[0], budget[1])
            measured = dict(pool.map(measure_one, BUDGETS.items()))

        for name, budget in BUDGETS.items():
            files, size = measured[name]
            print(f"budget {name}: {len(files)} files, {size} bytes "
                  f"({budget[0]} [{budget[1]}])")
            if not measure:
                failures += budget_failures(name, budget, files, size)

        if not measure:
            # setup.h is imm.h plus the machinery, so it must break the
            # screen budget. If it ever does not, the forbidden list has
            # stopped naming anything real.
            files, size = measured["setup"]
            if not budget_failures("imm", BUDGETS["imm"], files, size):
                failures.append("self-test: setup.h passes the imm.h budget")

            header_jobs = [(header, backend, defines)
                           for header, backends, defines in HEADERS
                           for backend in backends]
            with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
                results = pool.map(lambda job: check_header(work, job),
                                   header_jobs)
            failures += [r for r in results if r]
            print(f"headers: {len(header_jobs)} alone compiles "
                  f"({len(HEADERS)} headers, {len(BACKENDS)} backends)")

    if failures:
        print("\nheader checks FAILED:", file=sys.stderr)
        for failure in failures:
            print(f"  {failure}", file=sys.stderr)
        return 1
    print("header checks ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

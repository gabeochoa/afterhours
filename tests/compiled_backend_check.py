#!/usr/bin/env python3
"""Build one drawing and graphics game both ways, and compare pixels.

The game is tests/fixtures/compiled_backend/probe.cpp. For each backend it
is built through tools/afterhours_lib.mk exactly as a downstream game
would -- its own afterhours_config.h, the core and backend groups, library
objects at -O2 and its own unit at -O0 -- and then again header-only from
the same source and config. The output has to agree byte for byte: a pixel
hash and samples where there is a GPU, the recorded draw calls where there
is not. compiled_backend_test.cpp runs this in the suite.

    python3 tests/compiled_backend_check.py [--backends none,psx,raylib,sokol]

Sokol is Darwin only here, because that is where this repo can run a Metal
device, and a backend whose headless init finds no GPU says SKIP in both
modes rather than failing. The link still happened, which is half of what
this is for: the probe takes the address of every draw declaration, so a
body nobody compiled, or one spelled as a second overload, is a link
error and not a scene that quietly drew less.

Two units a game already owned stay the game's. A sokol game compiles one
SOKOL_IMPL translation unit, and the Metal readback in it touches sokol's
internals, so it cannot move into an archive object beside it. A PSX game
compiles stb_image somewhere. Both are built here, per mode, rather than
pretended away.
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
PROBE = ROOT / "tests/fixtures/compiled_backend/probe.cpp"
failures = []

BACKENDS = {
    "none": "AFTER_HOURS_USE_NONE",
    "psx": "AFTER_HOURS_USE_PSX",
    "raylib": "AFTER_HOURS_USE_RAYLIB",
    "sokol": "AFTER_HOURS_USE_SOKOL",
}

SOKOL_FRAMEWORKS = [
    "-framework", "Metal", "-framework", "MetalKit", "-framework", "Cocoa",
    "-framework", "QuartzCore", "-framework", "AudioToolbox",
    "-framework", "Foundation",
]
RAYLIB_FRAMEWORKS = [
    "-framework", "OpenGL", "-framework", "CoreFoundation",
    "-framework", "Cocoa", "-framework", "IOKit", "-framework", "CoreGraphics",
    "-framework", "CoreVideo", "-framework", "QuartzCore",
    "-framework", "CoreAudio", "-lobjc",
]


def check(ok, what, detail=""):
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok:
        failures.append(what)
        if detail:
            print(detail[-6000:])


def run(args, cwd=None):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True)


def link_flags(backend, args):
    if backend == "sokol":
        return SOKOL_FRAMEWORKS
    if backend != "raylib":
        return []
    if platform.system() == "Darwin":
        return [str(Path(args.raylib_lib) / "libraylib.a")] + RAYLIB_FRAMEWORKS
    return [f"-L{args.raylib_lib}", "-lraylib", "-lGL", "-lX11", "-lEGL"]


def common_flags(work, backend, args):
    flags = [
        f"-I{ROOT}", "-isystem", str(work / "include"), "-isystem",
        str(ROOT / "vendor"),
    ]
    if args.brew_include:
        flags += ["-isystem", args.brew_include]
    if backend == "raylib":
        flags.append(f"-I{args.raylib_include}")
    return flags


def extra_unit(work, backend):
    """The unit a game on this backend already had to compile, if any."""
    if backend == "sokol":
        return ROOT / "examples/web/sokol_impl.cc", ["-x", "objective-c++"]
    if backend == "psx":
        source = work / "stb_image.cpp"
        source.write_text(
            '#include "src/config.h"\n'
            "#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION\n"
            '#include "src/backends/psx/image_decode.h"\n')
        return source, []
    return None, []


def build_compiled(work, backend, args, extra, extra_flags):
    common = " ".join(common_flags(work, backend, args))
    objects = "game.o" + (" extra.o" if extra else "")
    makefile = f"""
AH_ROOT := {ROOT}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_LIB_GROUPS := core backend
AH_COMMON_FLAGS := {common}
CXX := {args.cxx}
all: game
include $(AH_ROOT)/tools/afterhours_lib.mk
game.o: {PROBE}
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@
"""
    if extra:
        makefile += f"""extra.o: {extra}
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) {' '.join(extra_flags)} -O0 -c $< -o $@
"""
    makefile += f"""game: {objects} $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)
\t$(CXX) $^ {' '.join(link_flags(backend, args))} -o $@
-include game.o.d
"""
    (work / "Makefile").write_text(makefile)
    return run(["make", "-j2"], cwd=work)


def build_header_only(work, backend, args, extra, extra_flags):
    flags = [args.cxx, "-std=c++20", "-Wall", "-Wextra", "-O0", "-g",
             *common_flags(work, backend, args), f"-I{work}",
             '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
    objects = []
    game = run([*flags, "-MD", "-MP", "-MF", str(work / "header_only.o.d"),
                "-c", str(PROBE), "-o", str(work / "header_only.o")])
    if game.returncode != 0:
        return game
    objects.append(work / "header_only.o")
    if extra:
        built = run([*flags, *extra_flags, "-c", str(extra),
                     "-o", str(work / "extra_header_only.o")])
        if built.returncode != 0:
            return built
        objects.append(work / "extra_header_only.o")
    return run([args.cxx, *[str(o) for o in objects],
                *link_flags(backend, args), "-o", str(work / "game_header_only")])


def one_backend(parent, backend, args):
    print(f"{backend}:")
    work = parent / backend
    (work / "include").mkdir(parents=True)
    (work / "include/afterhours").symlink_to(ROOT)
    (work / "afterhours_config.h").write_text(
        f"#define {BACKENDS[backend]}\n#define AFTER_HOURS_CONFIG_ID 30\n"
        f'#define AFTERHOURS_PROBE_FONT "{ROOT / "src/assets/fonts/Roboto-Regular.ttf"}"\n')
    extra, extra_flags = extra_unit(work, backend)

    built = build_compiled(work, backend, args, extra, extra_flags)
    check(built.returncode == 0, "the glue builds the library and the game",
          built.stdout + built.stderr)
    if built.returncode != 0:
        return
    members = run(["ar", "t", str(work / "build/afterhours/libafterhours.a")]).stdout
    check("drawing" in members and "graphics_common" in members,
          "the archive holds drawing and graphics objects", members)
    # The point of the exercise, read off the dependency file rather than
    # believed: a compiled game unit never saw a drawing or backend body,
    # a headless GL context or rlgl.
    deps = (work / "game.o.d").read_text()
    bodies = ("drawing_helpers_impl.h", "graphics_impl.h",
              "graphics_common_impl.h", "backend_impl.h", "headless.h",
              "windowed.h", "/rlgl.h")
    check("draw_api.h" in deps and not any(body in deps for body in bodies),
          "the compiled unit saw declarations and no impl", deps[-2000:])

    if backend in ("raylib", "sokol"):
        # Nothing but init. The backend registers itself from an inline
        # variable in its header; if that reference ever moves into the
        # archive object, this program finds no backend and says so.
        (work / "init_only.cpp").write_text(
            '#include "src/graphics.h"\n'
            "#include <cstdio>\n"
            "int main() {\n"
            "  afterhours::graphics::Config cfg;\n"
            "  cfg.display = afterhours::graphics::DisplayMode::Headless;\n"
            "  cfg.width = 32; cfg.height = 24;\n"
            "  if (!afterhours::graphics::init(cfg)) {\n"
            '    std::printf("SKIP no headless GPU\\n"); return 0;\n'
            "  }\n"
            '  std::printf("registered\\n");\n'
            "  afterhours::graphics::shutdown();\n"
            "}\n")
        flags = [args.cxx, "-std=c++20", "-O0",
                 *common_flags(work, backend, args), f"-I{work}",
                 "-DAH_COMPILED=1",
                 '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
        built_init = run([*flags, "-c", str(work / "init_only.cpp"),
                          "-o", str(work / "init_only.o")])
        if built_init.returncode == 0:
            objects = [work / "init_only.o"]
            if extra:
                objects.append(work / "extra.o")
            built_init = run(
                [args.cxx, *[str(o) for o in objects],
                 str(work / "build/afterhours/config_check.o"),
                 str(work / "build/afterhours/libafterhours.a"),
                 *link_flags(backend, args), "-o", str(work / "init_only")])
        ran = run([str(work / "init_only")], cwd=work) \
            if built_init.returncode == 0 else built_init
        check(built_init.returncode == 0 and ran.returncode == 0 and
              ("registered" in ran.stdout or "SKIP" in ran.stdout),
              "init alone finds a registered backend",
              built_init.stdout + built_init.stderr + ran.stdout + ran.stderr)
        print("    init only: " +
              ("registered" if "registered" in ran.stdout else "SKIP"))

    plain = build_header_only(work, backend, args, extra, extra_flags)
    check(plain.returncode == 0, "the same source builds header-only",
          plain.stdout + plain.stderr)
    if plain.returncode != 0:
        return
    header_deps = (work / "header_only.o.d").read_text()
    check("drawing_helpers_impl.h" in header_deps and
          "graphics_common_impl.h" in header_deps and
          (backend in ("none", "psx") or "backend_impl.h" in header_deps),
          "the header-only unit did see the bodies")

    compiled = run([str(work / "game")], cwd=work)
    header = run([str(work / "game_header_only")], cwd=work)
    check(compiled.returncode == 0 and header.returncode == 0,
          "both run", compiled.stdout + compiled.stderr + header.stdout +
          header.stderr)
    check(compiled.stdout == header.stdout and "failures 0" in compiled.stdout,
          "compiled and header-only answer byte for byte the same",
          compiled.stdout + "--- header-only\n" + header.stdout)
    for line in compiled.stdout.splitlines():
        if line.startswith(("references", "frame", "target", "calls", "SKIP",
                            "psx", "texture", "blend", "graphics", "camera",
                            "shader", "capture", "resized", "common",
                            "screenshot")):
            print("    " + line)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--backends", default="")
    parser.add_argument("--raylib-include",
                        default=os.environ.get("RAYLIB_INCLUDE", ""))
    parser.add_argument("--raylib-lib", default=os.environ.get("RAYLIB_LIB", ""))
    parser.add_argument("--brew-include", default="")
    args = parser.parse_args()
    if not args.raylib_include and shutil.which("brew"):
        prefix = run(["brew", "--prefix", "raylib"]).stdout.strip()
        if prefix:
            args.raylib_include = str(Path(prefix) / "include")
            args.raylib_lib = str(Path(prefix) / "lib")

    names = [n for n in args.backends.split(",") if n] or list(BACKENDS)
    if platform.system() != "Darwin" and "sokol" in names and not args.backends:
        names.remove("sokol")
        print("sokol: not run, no Metal device on this platform")
    unknown = [n for n in names if n not in BACKENDS]
    if unknown:
        print(f"unknown backend {unknown}")
        return 1

    with tempfile.TemporaryDirectory(prefix="afterhours-backend-") as tmp:
        for backend in names:
            one_backend(Path(tmp), backend, args)

    if failures:
        print(f"compiled backend: {len(failures)} failure(s)")
        return 1
    print("compiled backend: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

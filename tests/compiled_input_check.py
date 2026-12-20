#!/usr/bin/env python3
"""Poll the same injected frame compiled and header-only, per backend.

The input tests are where input semantics are tested. This is where the
move is, and the move is the one with a branch in every body: raylib,
sokol and the stubs each answer one declared API, and E2E test mode is
inside nearly all of it. So each arm is built through
tools/afterhours_lib.mk with E2E on, driven through the injector from
the game unit (which is also what proves the injector's inline state is
one copy across the archive boundary), and required to answer byte for
byte what the same source answers header-only. The collector runs too,
because it stays in the header and now reaches the backend through
declarations.

Sokol is Metal here and the suite only builds it on macOS, so that arm
is built where the suite builds sokol at all. Nothing is skipped
quietly: the arm is named in the output either way.

    python3 tests/compiled_input_check.py [--cxx clang++]
        [--brew-include /opt/homebrew/include]
        [--raylib-prefix /opt/homebrew/Cellar/raylib/5.5]
"""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

# One source for the three arms. Reads are stored before they are
# printed, because several consume something and argument order is not
# a contract. Bodies a headless run must not call (drawing text, loading
# a mappings file, asking an unopened window for a pad's name) are named
# from a branch that is never taken, which is what makes the linker
# need them.
MAIN = r'''
#include <cstdio>
#include <string>
#include <vector>

#include "src/plugins/input_system.h"
#include "src/plugins/e2e_testing/test_input.h"

using namespace afterhours;
namespace inj = testing::input_injector;
namespace test_input = testing::test_input;

void reset() {
  test_input::detail::test_mode = true;
  test_input::reset_all();
  input::reset_mouse_button_edges();
}

void show(const char *what, const std::vector<input::ActionDone> &actions) {
  std::printf("%s %zu", what, actions.size());
  for (const auto &a : actions)
    std::printf(" [%d medium=%d pad=%d amount=%.3f key=%d mods=%d]",
                a.action, static_cast<int>(a.medium), a.id,
                a.amount_pressed, a.matched_key, a.required_modifiers);
  std::printf("\n");
}

int main(int argc, char **) {
  const auto button =
      static_cast<input::GamepadButton>(gamepad_buttons::RIGHT_FACE_DOWN);
  const auto axis = static_cast<input::GamepadAxis>(gamepad_axes::LEFT_X);

  reset();
  inj::set_mouse_position(10.f, 10.f);
  inj::set_mouse_position(17.f, 25.f);
  inj::set_mouse_position(20.f, 30.f);
  test_input::simulate_mouse_press();
  inj::set_mouse_wheel(1.5f, 2.5f, WheelDeltaKind::Precise);
  inj::set_pinch(0.25f);
  inj::set_key_held(keys::A);
  inj::set_key_down(keys::B);
  test_input::push_char('x');
  inj::set_gamepad_available(0, true);
  inj::set_gamepad_button_down(0, gamepad_buttons::RIGHT_FACE_DOWN);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.75f);

  const auto pos = input::get_mouse_position();
  const auto delta = input::get_mouse_delta();
  const bool down = input::is_mouse_button_down(0);
  const bool pressed = input::is_mouse_button_pressed(0);
  const bool up = input::is_mouse_button_up(0);
  const bool released = input::is_mouse_button_released(0);
  const bool button_7 = input::is_mouse_button_down(7);
  const bool focused = input::is_window_focused();
  const bool a_down = input::is_key_down(keys::A);
  const bool a_peek = input::peek_key_down(keys::A);
  const bool b_pressed = input::is_key_pressed(keys::B);
  const int ch = input::get_char_pressed();
  const float wheel = input::get_mouse_wheel_move();
  const auto wheel_v = input::get_mouse_wheel_move_v();
  const auto kind = input::get_mouse_wheel_kind();
  const bool pad = input::is_gamepad_available(0);
  const float stick = input::get_gamepad_axis_mvt(0, axis);
  const bool pad_down = input::is_gamepad_button_down(0, button);
  const bool pad_pressed = input::is_gamepad_button_pressed(0, button);
  const bool pinching = input::is_pinching();
  const float pinch = input::get_pinch_delta();
  const auto availability = input::gesture_availability();
  std::printf("direct pos=%.1f,%.1f delta=%.1f,%.1f mouse=%d%d%d%d%d "
              "focused=%d key=%d%d%d char=%d wheel=%.2f/%.2f,%.2f kind=%d "
              "pad=%d stick=%.2f pad_button=%d%d pinch=%d/%.2f avail=%d\n",
              pos.x, pos.y, delta.x, delta.y, down, pressed, up, released,
              button_7, focused, a_down, a_peek, b_pressed, ch, wheel,
              wheel_v.x, wheel_v.y, static_cast<int>(kind), pad, stick,
              pad_down, pad_pressed, pinching, pinch,
              static_cast<int>(availability));

  // Presses are delivered on the frame after they are injected, and a
  // wheel that was read is gone.
  test_input::reset_frame();
  const bool b_now = input::is_key_pressed(keys::B);
  const bool b_repeat = input::is_key_pressed_repeat(keys::B);
  const bool pad_now = input::is_gamepad_button_pressed(0, button);
  const float wheel_now = input::get_mouse_wheel_move();
  test_input::simulate_mouse_release();
  const bool mouse_released = input::is_mouse_button_released(0);
  std::printf("next frame key=%d%d pad=%d wheel=%.2f released=%d\n", b_now,
              b_repeat, pad_now, wheel_now, mouse_released);

  // Names and icons are the raylib arm's long switches and the other
  // arms' stubs, and they are most of what left the header.
  std::printf("names button=%s icon=%s escape=%s space=%s\n",
              input::name_for_button(button).c_str(),
              input::icon_for_button(button).c_str(),
              input::icon_for_key(keys::ESCAPE).c_str(),
              input::icon_for_key(keys::SPACE).c_str());

  // The collector stays in the header, so this is the templates reaching
  // a compiled backend: a key, a pad button, a stick and a mouse axis.
  reset();
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);
  Entity &entity = collection.createEntity();
  entity.addComponent<input::ProvidesInputConfig>();
  EntityHelper::registerSingleton<input::ProvidesInputConfig>(entity);
  collection.merge_entity_arrays();
  input::InputCollector collector;
  input::ProvidesMaxGamepadID pads;
  input::ProvidesInputMapping mapping{{
      {1, {input::KeyChord{keys::A}}},
      {2, {button}},
      {3, {input::GamepadAxisWithDir{axis, 1}}},
      {4, {input::MouseAxisWithDir{input::MouseAxis::X, 1}}},
  }};
  inj::set_mouse_position(0.f, 0.f);
  inj::set_key_down(keys::A);
  inj::set_gamepad_available(0, true);
  inj::set_gamepad_button_down(0, gamepad_buttons::RIGHT_FACE_DOWN);
  inj::set_gamepad_axis(0, gamepad_axes::LEFT_X, 0.75f);
  test_input::reset_frame();
  inj::set_mouse_position(40.f, 0.f);
  input::InputSystem system;
  system.for_each_with(entity, collector, pads, mapping, 1.f / 60.f);
  std::printf("collector max_pad=%d activity=%d%d since=%.4f\n",
              pads.max_gamepad_available, collector.activity.any,
              collector.activity.pressed, collector.since_last_input);
  show("inputs", collector.inputs);
  show("pressed", collector.inputs_pressed);
  show("repeat", collector.inputs_pressed_repeat);
  EntityHelper::set_default_collection(nullptr);

  if (argc == 999) {
    // Never taken, and not an address comparison the compiler can fold
    // away: these are the bodies a headless run must not call.
    input::draw_text("x", 0, 0, 12);
    input::set_gamepad_mappings("");
    input::try_load_gamepad_mappings();
    std::printf("%s %d %d\n", input::get_gamepad_name(0).c_str(),
                input::get_gamepad_axis_count(0),
                input::get_gamepad_button_pressed());
  }
  std::printf("sizeof collector %zu mapping %zu\n",
              sizeof(input::InputCollector),
              sizeof(input::ProvidesInputMapping));
  return 0;
}
'''

BACKENDS = {
    "none": "AFTER_HOURS_USE_NONE",
    "raylib": "AFTER_HOURS_USE_RAYLIB",
    "sokol": "AFTER_HOURS_USE_SOKOL",
}

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_COMMON_FLAGS := -I$(AH_ROOT) -isystem $(AH_ROOT)/vendor -isystem {brew} -I{raylib}/include -I{include} -DFMT_HEADER_ONLY
AH_LIB_GROUPS := core input
CXX := {cxx}
all: game
include $(AH_ROOT)/tools/afterhours_lib.mk
game.o: main.cpp
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@
game: game.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB) {extra}
\t$(CXX) $^ {link} -o $@
-include game.o.d
"""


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


def link_flags(backend, raylib):
    if backend == "raylib":
        if sys.platform == "darwin":
            return (f"{raylib}/lib/libraylib.a -framework OpenGL "
                    "-framework CoreFoundation -framework Cocoa "
                    "-framework IOKit -framework CoreGraphics "
                    "-framework CoreVideo -framework QuartzCore "
                    "-framework CoreAudio -lobjc")
        return f"-L{raylib}/lib -lraylib -lGL -lX11 -lEGL"
    if backend == "sokol":
        return ("-framework Metal -framework MetalKit -framework Cocoa "
                "-framework QuartzCore -framework AudioToolbox "
                "-framework Foundation")
    return ""


def sokol_impl(work, args, include, compiled):
    """The sokol implementation unit a game already owns, in the mode the
    game beside it is in."""
    out = work / ("sokol_impl_compiled.o" if compiled else "sokol_impl.o")
    flags = [args.cxx, "-std=c++20", "-O0", "-x", "objective-c++",
             "-I", str(ROOT), "-isystem", str(ROOT / "vendor"),
             "-isystem", args.brew_include, "-I", str(include),
             "-DFMT_HEADER_ONLY", "-I", str(work),
             '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
    if compiled:
        flags.append("-DAH_COMPILED=1")
    built = run(flags + ["-c", str(ROOT / "examples/web/sokol_impl.cc"),
                         "-o", str(out)])
    return out, built


def arm(work, backend, args):
    work.mkdir(parents=True)
    include = work / "include"
    include.mkdir()
    (include / "afterhours").symlink_to(ROOT)
    (work / "main.cpp").write_text(MAIN)
    # E2E and a component limit that is not the default, so the config
    # has to reach the library unit and the fingerprint has two axes
    # this move depends on to agree about.
    (work / "afterhours_config.h").write_text(
        f"#define {BACKENDS[backend]}\n"
        "#define AFTER_HOURS_ENABLE_E2E_TESTING\n"
        "#define AFTER_HOURS_MAX_COMPONENTS 192\n"
        "#define AFTER_HOURS_CONFIG_ID 32\n")

    extra = ""
    if backend == "sokol":
        obj, built = sokol_impl(work, args, include, compiled=True)
        check(built.returncode == 0, "sokol: the game's sokol unit builds",
              built.stdout + built.stderr)
        if built.returncode != 0:
            return
        extra = str(obj)
    link = link_flags(backend, args.raylib_prefix)
    (work / "Makefile").write_text(MAKEFILE.format(
        root=ROOT, cxx=args.cxx, brew=args.brew_include,
        raylib=args.raylib_prefix, include=include, extra=extra, link=link))

    built = run(["make", "-j2"], cwd=work)
    check(built.returncode == 0,
          f"{backend}: the glue builds core and input, and the game links",
          built.stdout + built.stderr)
    if built.returncode != 0:
        return
    units = [line for line in built.stdout.splitlines()
             if "/obj/src/lib/input_system.cpp.o" in line and " -c " in line]
    check(len(units) == 1 and "-O2 -gline-tables-only" in units[0],
          f"{backend}: the arm is one library object at -O2",
          built.stdout)
    again = run(["make", "-j2"], cwd=work)
    check(again.returncode == 0 and " -c " not in again.stdout,
          f"{backend}: a second make compiles nothing",
          again.stdout + again.stderr)

    common = [args.cxx, "-std=c++20", "-O0", "-g", "-I", str(ROOT),
              "-isystem", str(ROOT / "vendor"),
              "-isystem", args.brew_include,
              "-I", f"{args.raylib_prefix}/include", "-I", str(include),
              "-DFMT_HEADER_ONLY", "-I", str(work),
              '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
    plain_obj = run(common + ["-c", str(work / "main.cpp"),
                              "-o", str(work / "plain.o")])
    objects = [str(work / "plain.o")]
    ok = plain_obj.returncode == 0
    detail = plain_obj.stderr
    if backend == "sokol" and ok:
        obj, impl_built = sokol_impl(work, args, include, compiled=False)
        ok = impl_built.returncode == 0
        detail += impl_built.stdout + impl_built.stderr
        objects.append(str(obj))
    plain_exe = run([args.cxx] + objects + link.split() +
                    ["-o", str(work / "game_header_only")]) if ok else None
    check(ok and plain_exe.returncode == 0,
          f"{backend}: the same source builds header-only",
          detail + (plain_exe.stderr if plain_exe else ""))
    if not ok or plain_exe.returncode != 0:
        return

    compiled = run([str(work / "game")], cwd=work)
    plain = run([str(work / "game_header_only")], cwd=work)
    # The stubs say so on stderr, once per call, and a log line is not
    # the answer being compared. Stdout has to match exactly.
    check(compiled.returncode == 0 and plain.returncode == 0 and
          compiled.stdout == plain.stdout and
          "collector" in compiled.stdout,
          f"{backend}: compiled and header-only poll the same frame",
          compiled.stdout + "---\n" + plain.stdout + compiled.stderr[-2000:])
    if backend in ("raylib", "sokol"):
        # Agreement alone would also pass if the injector stopped
        # reaching either side.
        check("direct pos=20.0,30.0" in compiled.stdout and
              "inputs 4" in compiled.stdout,
              f"{backend}: the injected frame is the one that was read",
              compiled.stdout)
    print("".join(f"    {backend} " + line
                  for line in compiled.stdout.splitlines(True)))

    undefined, defined = symbols(work / "game.o")
    _, plain_defined = symbols(work / "plain.o")
    bodies = ("get_mouse_position", "is_key_pressed", "icon_for_key",
              "get_pinch_delta", "try_load_gamepad_mappings")

    def members(names, body):
        # Mangled member names, so a same-named free function or
        # injector accessor cannot stand in for input's.
        return [n for n in names if "5input" in n and body in n]

    check(all(members(undefined, b) for b in bodies) and
          not any(members(defined, b) for b in bodies),
          f"{backend}: the compiled game object references the arm, "
          "defines none of it",
          "\n".join(sorted(n for n in defined if "5input" in n)))
    check(any(members(plain_defined, b) for b in bodies),
          f"{backend}: the header-only object still carries it")

    # The dependency list is the other half of the move: a compiled
    # input unit that still parsed the drawing bodies would link just
    # as well. The injector is not in this list, because the game
    # includes it on purpose to inject.
    # The other half of every branch. Sokol's gamepad bodies are a
    # different set without E2E, so an E2E-only check would never have
    # parsed them. Compile only: a headless run has no window to poll.
    (work / "afterhours_config_no_e2e.h").write_text(
        f"#define {BACKENDS[backend]}\n"
        "#define AFTER_HOURS_MAX_COMPONENTS 192\n"
        "#define AFTER_HOURS_CONFIG_ID 32\n")
    plain_arm = run([args.cxx, "-std=c++20", "-O0", "-DAH_COMPILED=1",
                     "-I", str(ROOT), "-isystem", str(ROOT / "vendor"),
                     "-isystem", args.brew_include,
                     "-I", f"{args.raylib_prefix}/include",
                     "-I", str(include), "-DFMT_HEADER_ONLY",
                     "-I", str(work),
                     '-DAFTER_HOURS_USER_CONFIG="afterhours_config_no_e2e.h"',
                     "-c", str(ROOT / "src/lib/input_system.cpp"),
                     "-o", str(work / "input_no_e2e.o")])
    _, arm_defined = symbols(work / "input_no_e2e.o") \
        if plain_arm.returncode == 0 else (set(), set())
    check(plain_arm.returncode == 0 and
          all(members(arm_defined, b) for b in bodies),
          f"{backend}: the arm also compiles without E2E, bodies and all",
          plain_arm.stderr)

    deps = (work / "game.o.d").read_text()
    gone = ("drawing_helpers.h", "window_manager.h", "magic_enum.hpp",
            "input_system_impl.h")
    check(not any(g in deps for g in gone),
          f"{backend}: the compiled game unit parses no backend bodies",
          "\n".join(g for g in gone if g in deps))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--brew-include", default="/opt/homebrew/include")
    parser.add_argument("--raylib-prefix",
                        default="/opt/homebrew/Cellar/raylib/5.5")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="afterhours-input-") as tmp:
        work = Path(tmp)
        for backend in ("none", "raylib"):
            arm(work / backend, backend, args)
        if sys.platform == "darwin":
            arm(work / "sokol", "sokol", args)
        else:
            print("  note sokol is Metal in this suite and this is not "
                  "macOS, so that arm is not built here")

    if failures:
        print(f"compiled input: {len(failures)} failure(s)")
        return 1
    print("compiled input: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

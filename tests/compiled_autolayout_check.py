#!/usr/bin/env python3
"""Lay the same trees out compiled and header-only, and require agreement.

tests/autolayout_test.cpp is where the solver is tested. This is where the
move is: a game built through tools/afterhours_lib.mk with no groups named
(so core and ui, the default a game gets), its own unit at -O0 calling the
solver for real, and the same source header-only. The answers have to match
byte for byte, and the compiled game object has to reference the solver
rather than carry it, because a move that only compiles is the failure this
invites: a body nobody linked, or a header that quietly kept it.

Not folded into compiled_library_check.py on purpose. That game is core
only and needs no fmt; the solver does, and making the core test carry UI
flags would hide which group asks for what.

    python3 tests/compiled_autolayout_check.py [--cxx clang++]
        [--brew-include /opt/homebrew/include]
"""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

# Trees that reach the moved bodies rather than one entry point: padding,
# margins, gap, percent, children(), weighted expand, a min floor, a
# max constraint, wrapping, an absolute panel re-laid out as a subtree,
# grid snapping, a stale child id, and text measured through the caller's
# own function with a baseline row. Rects are printed, not asserted against
# numbers written here: autolayout_test owns what the answer should be, this
# owns the two modes giving the same one.
MAIN = r'''
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "src/plugins/autolayout.h"

using namespace afterhours;
using namespace afterhours::ui;

struct Tree {
  std::vector<std::unique_ptr<Entity>> entities;
  window_manager::Resolution resolution{1280, 720};

  Entity &make(Size w, Size h) {
    entities.push_back(std::make_unique<Entity>());
    Entity &e = *entities.back();
    UIComponent &c = e.addComponent<UIComponent>(e.id);
    c.set_desired_width(w);
    c.set_desired_height(h);
    return e;
  }

  void add(Entity &parent, Entity &child) {
    parent.get<UIComponent>().add_child(child.id);
    child.get<UIComponent>().set_parent(parent.id);
  }

  std::vector<Entity *> mapping(EntityID omit = -1) {
    EntityID mx = 0;
    for (const auto &e : entities)
      mx = std::max(mx, e->id);
    std::vector<Entity *> out(static_cast<size_t>(mx) + 1, nullptr);
    for (const auto &e : entities)
      if (e->id != omit)
        out[static_cast<size_t>(e->id)] = e.get();
    return out;
  }

  void run(Entity &root, bool snap = false, EntityID omit = -1) {
    AutoLayout::autolayout(root.get<UIComponent>(), resolution, mapping(omit),
                           snap, 1.25f, 3.f, 1.5f);
  }
};

void show(const char *what, Entity &e) {
  const UIComponent &c = e.get<UIComponent>();
  const auto r = c.rect();
  std::printf("%-12s rect %.3f %.3f %.3f %.3f computed %.3f %.3f "
              "padd %.3f %.3f margin %.3f %.3f children %zu\n",
              what, r.x, r.y, r.width, r.height, c.computed[Axis::X],
              c.computed[Axis::Y], c.computed_padd[Axis::X],
              c.computed_padd[Axis::Y], c.computed_margin[Axis::X],
              c.computed_margin[Axis::Y], c.children.size());
}

UIComponent &cmp_of(Entity &e) { return e.get<UIComponent>(); }

int main() {
  {
    Tree t;
    Entity &root = t.make(pixels(640), pixels(400));
    cmp_of(root).set_desired_padding(pixels(20), Axis::X);
    cmp_of(root).set_desired_padding(pixels(10), Axis::Y);
    cmp_of(root).desired_gap = pixels(8.f);
    Entity &header = t.make(percent(1.0f), pixels(48));
    Entity &body = t.make(percent(1.0f), expand());
    cmp_of(body).set_flex_direction(FlexDirection::Row);
    cmp_of(body).desired_gap = pixels(6.f);
    Entity &sidebar = t.make(pixels(140), percent(1.0f));
    Entity &main_pane = t.make(expand(2.f), percent(1.0f));
    Entity &aside = t.make(expand(), percent(0.5f));
    cmp_of(header).set_max_height(pixels(40));
    cmp_of(aside).set_desired_margin(pixels(4), Axis::X);
    Entity &footer = t.make(children(), children());
    cmp_of(footer).set_flex_direction(FlexDirection::Row);
    Entity &chip_a = t.make(pixels(70), pixels(24));
    cmp_of(chip_a).set_min_width(pixels(82));
    Entity &chip_b = t.make(pixels(50), pixels(30));
    Entity &stale = t.make(pixels(10), pixels(10));
    t.add(root, header);
    t.add(root, body);
    t.add(body, sidebar);
    t.add(body, main_pane);
    t.add(body, aside);
    t.add(root, footer);
    t.add(footer, chip_a);
    t.add(footer, chip_b);
    t.add(footer, stale);
    // The stale child is a null hole in the mapping, the way a cleaned up
    // entity leaves one, so prune_stale_children has something to drop.
    t.run(root, false, stale.id);
    for (auto [name, e] :
         {std::pair{"root", &root}, {"header", &header}, {"body", &body},
          {"sidebar", &sidebar}, {"main", &main_pane}, {"aside", &aside},
          {"footer", &footer}, {"chip_a", &chip_a}, {"chip_b", &chip_b}})
      show(name, *e);

    // The same tree snapped, so the grid path answers too.
    t.run(root, true, stale.id);
    show("snapped", main_pane);
    show("snapped_ft", footer);
  }
  {
    Tree t;
    Entity &root = t.make(pixels(220), pixels(400));
    cmp_of(root).set_flex_direction(FlexDirection::Row);
    cmp_of(root).set_flex_wrap(FlexWrap::Wrap);
    std::vector<Entity *> cards;
    for (int i = 0; i < 5; i++) {
      Entity &card = t.make(pixels(100), pixels(50));
      t.add(root, card);
      cards.push_back(&card);
    }
    t.run(root);
    for (size_t i = 0; i < cards.size(); i++)
      show(("card" + std::to_string(i)).c_str(), *cards[i]);
  }
  {
    Tree t;
    Entity &root = t.make(pixels(400), pixels(400));
    Entity &panel = t.make(pixels(100), pixels(100));
    cmp_of(panel).make_absolute();
    cmp_of(panel).absolute_pos_x = 30.f;
    cmp_of(panel).absolute_pos_y = 40.f;
    t.add(root, panel);
    Entity &inner = t.make(percent(0.5f), expand());
    t.add(panel, inner);
    Entity &sibling = t.make(pixels(50), pixels(50));
    t.add(root, sibling);
    t.run(root);
    show("panel", panel);
    show("inner", inner);
    cmp_of(panel).set_desired_width(pixels(200));
    cmp_of(sibling).computed[Axis::X] = -777.f;
    AutoLayout::autolayout_subtree(cmp_of(panel), t.resolution, t.mapping());
    show("panel2", panel);
    show("inner2", inner);
    std::printf("sibling untouched %.3f\n", cmp_of(sibling).computed[Axis::X]);
  }
  {
    // Text and baselines through the caller's own measure function, driving
    // the pass by hand the way a game with its own font stack does.
    Tree t;
    Entity &root = t.make(pixels(400), pixels(100));
    cmp_of(root).set_flex_direction(FlexDirection::Row);
    cmp_of(root).set_align_items(AlignItems::Baseline);
    auto text_child = [&](float font_px, const char *label) -> Entity & {
      Entity &e = t.make(Size{.dim = Dim::Text, .value = 0.f},
                         Size{.dim = Dim::Text, .value = 0.f});
      cmp_of(e).font_size_explicitly_set = true;
      cmp_of(e).font_size = pixels(font_px);
      e.addComponent<HasLabel>().label = label;
      t.add(root, e);
      return e;
    };
    Entity &small = text_child(20.f, "small");
    Entity &large = text_child(40.f, "large text");
    Entity &avatar = t.make(pixels(20), pixels(20));
    t.add(root, avatar);

    AutoLayout al(t.resolution, t.mapping());
    al.set_measure_text_fn(
        [](const std::string &, const std::string &s, float fs, float) {
          return Vector2Type{static_cast<float>(s.size()) * 10.f, fs};
        });
    al.set_baseline_fn(
        [](const std::string &, float fs) { return 0.8f * fs; });
    al.build_cmp_cache();
    // Through the vtable, because to_cmp is the key function now.
    AutoLayout &base = al;
    std::printf("to_cmp %d has_cmp %d %d cmp %d\n",
                static_cast<int>(base.to_cmp(small.id).id == small.id),
                al.has_cmp(small.id), al.has_cmp(9999),
                static_cast<int>(al.cmp(large.id).id == large.id));
    std::printf("text %.3f %.3f baseline %.3f snap %.3f %.3f %.3f grid %.3f\n",
                al.get_text_size_for_axis(cmp_of(large), Axis::X),
                al.get_text_size_for_axis(cmp_of(large), Axis::Y),
                al.baseline_offset(cmp_of(large)).value_or(-1.f),
                al.snap_to_8pt_grid(13.f, Axis::X),
                al.snap_to_8pt_grid(13.f, Axis::X, AutoLayout::SnapDir::Down),
                al.snap_to_8pt_grid(13.f, Axis::X, AutoLayout::SnapDir::Up),
                al.grid_unit());
    al.prune_stale_children(cmp_of(root));
    al.reset_and_calculate_standalone(cmp_of(root));
    al.calculate_those_with_parents(cmp_of(root));
    al.calculate_those_with_children(cmp_of(root));
    al.solve_violations(cmp_of(root));
    al.compute_relative_positions(cmp_of(root));
    al.compute_rect_bounds(cmp_of(root));
    show("small", small);
    show("large", large);
    show("avatar", avatar);
  }
  std::printf("sizeof Entity %zu UIComponent %zu AutoLayout %zu\n",
              sizeof(Entity), sizeof(UIComponent), sizeof(AutoLayout));
  return 0;
}
'''

# 192 rather than the default, so the config has to reach the library unit
# for Entity to be the same type on both sides.
CONFIG = """
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 29
"""

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_COMMON_FLAGS := -I$(AH_ROOT) -isystem $(AH_ROOT)/vendor -isystem {brew} -DFMT_HEADER_ONLY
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


def run(args, cwd=None):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True)


def symbols(obj):
    """(undefined, defined) mangled names. Itanium spelling, which is what
    clang on macOS and Linux both emit; this test is built by the Makefile."""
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
    parser.add_argument("--brew-include", default="/opt/homebrew/include")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="afterhours-autolayout-") as tmp:
        work = Path(tmp)
        (work / "main.cpp").write_text(MAIN)
        (work / "afterhours_config.h").write_text(CONFIG)
        (work / "Makefile").write_text(
            MAKEFILE.format(root=ROOT, cxx=args.cxx, brew=args.brew_include))

        built = run(["make", "-j2"], cwd=work)
        check(built.returncode == 0,
              "the glue builds core and ui, and the game links the solver",
              built.stdout + built.stderr)
        if built.returncode != 0:
            return 1
        solver = [line for line in built.stdout.splitlines()
                  if "/obj/src/lib/autolayout.cpp.o" in line and " -c " in line]
        check(len(solver) == 1 and "-O2 -gline-tables-only" in solver[0],
              "the solver is one library object at -O2 -gline-tables-only",
              built.stdout)
        members = run(["ar", "t",
                       str(work / "build/afterhours/libafterhours.a")]).stdout
        check("autolayout" in members and "config_check" not in members,
              "the archive holds it, and not the game-side check", members)
        again = run(["make", "-j2"], cwd=work)
        check(again.returncode == 0 and " -c " not in again.stdout,
              "a second make compiles nothing", again.stdout + again.stderr)

        common = [args.cxx, "-std=c++20", "-O0", "-g", "-I", str(ROOT),
                  "-isystem", str(ROOT / "vendor"),
                  "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
                  "-I", str(work),
                  '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
        plain_obj = run(common + ["-c", str(work / "main.cpp"),
                                  "-o", str(work / "plain.o")])
        plain_exe = run([args.cxx, str(work / "plain.o"),
                         "-o", str(work / "game_header_only")])
        check(plain_obj.returncode == 0 and plain_exe.returncode == 0,
              "the same source builds header-only with nothing to link",
              plain_obj.stderr + plain_exe.stderr)

        compiled = run([str(work / "game")])
        plain = run([str(work / "game_header_only")])
        check(compiled.returncode == 0 and plain.returncode == 0 and
              compiled.stdout == plain.stdout and "snapped" in compiled.stdout,
              "compiled and header-only lay out byte for byte the same",
              compiled.stdout + "---\n" + plain.stdout)
        print("".join("    " + line
                      for line in compiled.stdout.splitlines(True)))

        # The point of the move, checked rather than assumed: the game unit
        # references the solver and the vtable, and defines none of it,
        # while the header-only unit defines all of it.
        undefined, defined = symbols(work / "game.o")
        _, plain_defined = symbols(work / "plain.o")
        bodies = ("solve_violations", "compute_relative_positions",
                  "get_text_size_for_axis", "autolayout_subtree")
        check(all(any(b in name for name in undefined) for b in
                  ("solve_violations", "autolayout_subtree")) and
              not any(b in name for b in bodies for name in defined),
              "the compiled game object references the solver, defines none",
              "\n".join(sorted(n for n in defined if "AutoLayout" in n)))
        check(any("solve_violations" in name for name in plain_defined),
              "the header-only object still carries it")

    if failures:
        print(f"compiled autolayout: {len(failures)} failure(s)")
        return 1
    print("compiled autolayout: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

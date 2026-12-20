#!/usr/bin/env python3
"""Build, copy and merge the same configs compiled and header-only.

config_size_test guards the layout and the widget tests guard what a config
does. This is where the move is: a UI game built through
tools/afterhours_lib.mk with no groups named, its own unit at -O0 building
configs through the setters that stayed inline and then copying, moving,
merging, inheriting and resolving them through the bodies that moved, and
the same source header-only. The answers have to match byte for byte,
including the size and the noexcept traits, and the compiled game object
has to reference the moved bodies rather than carry them.

    python3 tests/compiled_component_config_check.py [--cxx clang++]
        [--brew-include /opt/homebrew/include]
"""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

# Every special member, an extension and a callback through each, a vector
# that has to move on reallocation, the override merge in place and by
# value and against a default config, inheritance both ways, automatic
# defaults, background resolution for a default, a custom, a disabled and a
# surface config, the type-scale warning and its warn_once, and the four
# deprecated presets. Fields are printed rather than asserted against
# numbers written here: the widget tests own what the answer should be, this
# owns the two modes giving the same one, and the size line is there so a
# layout change cannot hide behind a move.
MAIN = r'''
#include <cstdio>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "src/plugins/ui/component_config.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct Rating {
  int stars = 0;
};

void colour(const char *what, const std::optional<Color> &c) {
  if (c)
    std::printf(" %s=%d,%d,%d,%d", what, c->r, c->g, c->b, c->a);
  else
    std::printf(" %s=none", what);
}

void show(const char *what, const ComponentConfig &c) {
  std::printf("%-12s label='%s' debug='%s' size=%d/%.2f,%d/%.2f default=%d "
              "pad=%.2f,%.2f,%.2f,%.2f margin=%.2f,%.2f font='%s'/%.4f/%d "
              "flex=%d justify=%d align=%d wrap=%d gap=%.2f layer=%d+%d\n",
              what, c.label.c_str(), c.debug_name.c_str(),
              static_cast<int>(c.size.x_axis.dim), c.size.x_axis.value,
              static_cast<int>(c.size.y_axis.dim), c.size.y_axis.value,
              c.size.is_default, c.padding.top.value, c.padding.left.value,
              c.padding.bottom.value, c.padding.right.value, c.margin.top.value,
              c.margin.left.value, c.font_name.c_str(), c.font_size.value,
              static_cast<int>(c.font_weight),
              static_cast<int>(c.flex_direction),
              static_cast<int>(c.justify_content),
              static_cast<int>(c.align_items), static_cast<int>(c.flex_wrap),
              c.flex_gap.value, c.render_layer, c.render_layer_offset);
  std::printf("             usage=%d/%d disabled=%d hidden=%d tab=%d "
              "opacity=%.2f scale=%.2f rot=%.2f radius=%.2f round=%.2f "
              "tooltip='%s'/%.2f placeholder='%s' gradient=%d lines=%zu "
              "extensions=%zu shortcuts=%zu submit=%d absolute=%d blur=%.2f",
              static_cast<int>(c.color_usage),
              static_cast<int>(c.text_color_usage), c.disabled, c.hidden,
              c.skip_when_tabbing, c.opacity, c.scale, c.rotation,
              c.corner_radius.value_or(-1.f), c.roundness.value_or(-1.f),
              c.tooltip_text.c_str(), c.tooltip_delay, c.placeholder.c_str(),
              static_cast<int>(c.gradient.has_value()), c.lines.size(),
              c.extensions.size(), c.shortcuts.size(),
              static_cast<int>(static_cast<bool>(c.on_submit)), c.is_absolute,
              c.blur);
  colour("bg", c.custom_color);
  colour("text", c.custom_text_color);
  colour("tint", c.image_tint);
  std::printf(" border=%d shadow=%d glow=%d mask=%c overscan=%zu\n",
              static_cast<int>(c.has_border()),
              static_cast<int>(c.has_shadow()),
              static_cast<int>(c.has_glow()), c.mask_char.value_or('-'),
              c.virtual_list_overscan);
}

ComponentConfig rich() {
  ComponentConfig c;
  c.with_label("base")
      .with_debug_name("base_debug")
      .with_size(ComponentSize(pixels(320), pixels(120)))
      .with_padding(Padding::all(pixels(8)))
      .with_margin(Margin::all(pixels(4)))
      .with_custom_background(Color{10, 20, 30, 255})
      .with_custom_text_color(Color{240, 241, 242, 255})
      .with_font("ui", pixels(18))
      .with_font_weight(colors::FontWeight::Bold)
      .with_flex_direction(FlexDirection::Row)
      .with_gap(pixels(6))
      .with_corner_radius(9.f)
      .with_border(Color{1, 2, 3, 255}, 2.f)
      .with_shadow(ShadowStyle::Soft)
      .with_tooltip("tip", 0.25f)
      .with_placeholder("hint")
      .with_render_layer(3)
      .with_opacity(0.75f)
      .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255})
      .with_line(Vector2Type{0.f, 0.f}, Vector2Type{1.f, 1.f},
                 Color{9, 9, 9, 255})
      .with_on_submit([](std::string_view) {})
      .with_virtual_list_overscan(7);
  c.with(Rating{5});
  return c;
}

int main() {
  std::printf("sizeof %zu align %zu nothrow move %d/%d copy %d dtor %d\n",
              sizeof(ComponentConfig), alignof(ComponentConfig),
              std::is_nothrow_move_constructible_v<ComponentConfig>,
              std::is_nothrow_move_assignable_v<ComponentConfig>,
              std::is_nothrow_copy_constructible_v<ComponentConfig>,
              std::is_nothrow_destructible_v<ComponentConfig>);

  ComponentConfig plain;
  show("default", plain);
  ComponentConfig from_cstr = "Click Me";
  ComponentConfig from_view = std::string_view("a longer label than a small "
                                                "string buffer would hold");
  show("cstr", from_cstr);
  show("view", from_view);

  ComponentConfig base = rich();
  show("rich", base);

  // Every special member, and the extension and callback through each.
  ComponentConfig copied = base;
  ComponentConfig assigned;
  assigned = base;
  ComponentConfig moved = std::move(copied);
  ComponentConfig move_assigned;
  move_assigned = std::move(assigned);
  show("moved", moved);
  show("move_assign", move_assigned);
  std::printf("extension stars %d builder %s\n",
              extensions_all<Rating>(moved).at(0)->stars,
              ComponentConfigBuilder(base).build().label.c_str());

  // A vector of them, so reallocation has to move rather than copy.
  std::vector<ComponentConfig> many;
  for (int i = 0; i < 40; i++)
    many.push_back(rich().with_debug_name("row" + std::to_string(i)));
  std::printf("vector %zu first %s last %s stars %d\n", many.size(),
              many.front().debug_name.c_str(), many.back().debug_name.c_str(),
              extensions_all<Rating>(many.back()).at(0)->stars);

  ComponentConfig overrides;
  overrides.with_label("over")
      .with_debug_name("over_debug")
      .with_size(ComponentSize(percent(0.5f), pixels(40)))
      .with_padding(Padding::all(pixels(2)))
      .with_custom_background(Color{200, 10, 10, 255})
      .with_disabled(true)
      .with_skip_tabbing(true)
      .with_opacity(0.5f)
      .with_scale(1.5f)
      .with_rotation(30.f)
      .with_render_layer(9)
      .with_tooltip("other tip", 1.5f)
      .with_mask_char('*')
      .with_blur(4.f)
      .with_absolute_position(12.f, 34.f)
      .with_flex_direction(FlexDirection::Column)
      .with_wrap()
      .with_glow(Color{0, 255, 0, 255}, 6.f);
  show("overrides", overrides);
  show("merged", base.apply_overrides(overrides));
  ComponentConfig in_place = rich();
  in_place.apply_overrides_from(overrides);
  show("in place", in_place);
  show("base again", base);
  // Merging a default config too, which is the case the hand-written list
  // has to answer for a field at a time.
  show("merged none", base.apply_overrides(ComponentConfig{}));

  show("inherited", ComponentConfig::inherit_from(base, "child"));
  ComponentConfig child;
  child.apply_inheritable_from(overrides);
  show("inheritable", child);

  ComponentConfig automatic;
  automatic.apply_automatic_defaults();
  show("automatic", automatic);

  const Theme theme;
  for (const ComponentConfig *c : {&plain, &base, &overrides}) {
    const Color bg = c->resolve_background_color(theme);
    std::printf("resolved bg %d,%d,%d,%d usage %d disabled %d\n", bg.r, bg.g,
                bg.b, bg.a, static_cast<int>(c->color_usage), c->disabled);
  }
  ComponentConfig surface;
  surface.with_background(Theme::Usage::Surface);
  const Color bg = surface.resolve_background_color(theme);
  std::printf("surface bg %d,%d,%d,%d\n", bg.r, bg.g, bg.b, bg.a);

  // The type-scale warning, off and then on. warn_once makes the second call
  // with the same size quiet, which is part of the answer.
  plain.warn_if_off_the_type_scale(pixels(19));
  UIStylingDefaults::get().get_validation_config_mut().enforce_font_size_tiers =
      true;
  plain.warn_if_off_the_type_scale(pixels(19));
  plain.warn_if_off_the_type_scale(pixels(19));
  UIStylingDefaults::get().get_validation_config_mut().enforce_font_size_tiers =
      false;
  std::printf("warned\n");

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  show("magazine", magazine_style());
  show("card", card_style());
  show("form", form_style());
  show("auto", auto_spacing());
#pragma clang diagnostic pop
  return 0;
}
'''

CONFIG = """
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 37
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

    with tempfile.TemporaryDirectory(prefix="afterhours-component_config-") as tmp:
        work = Path(tmp)
        (work / "main.cpp").write_text(MAIN)
        (work / "afterhours_config.h").write_text(CONFIG)
        (work / "Makefile").write_text(
            MAKEFILE.format(root=ROOT, cxx=args.cxx, brew=args.brew_include))

        built = run(["make", "-j2"], cwd=work)
        check(built.returncode == 0,
              "the glue builds core and ui, and the game links the config bodies",
              built.stdout + built.stderr)
        if built.returncode != 0:
            return 1
        unit = [line for line in built.stdout.splitlines()
                if "/obj/src/lib/component_config.cpp.o" in line and " -c " in line]
        check(len(unit) == 1 and "-O2 -gline-tables-only" in unit[0],
              "the config is one library object at -O2 -gline-tables-only",
              built.stdout)
        members = run(["ar", "t",
                       str(work / "build/afterhours/libafterhours.a")]).stdout
        check("component_config" in members and "config_check" not in members,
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
              compiled.stdout == plain.stdout and
              "merged none" in compiled.stdout,
              "compiled and header-only merge byte for byte the same",
              compiled.stdout + "---\n" + plain.stdout)
        print("".join("    " + line
                      for line in compiled.stdout.splitlines(True)))

        # The point of the move, checked rather than assumed: the game unit
        # references the moved bodies and defines none of them, while the
        # header-only unit defines them.
        undefined, defined = symbols(work / "game.o")
        _, plain_defined = symbols(work / "plain.o")
        bodies = ("ComponentConfig20apply_overrides_from", "ComponentConfig12inherit_from", "ComponentConfig26warn_if_off_the_type_scale", "14magazine_style", "ComponentConfigC1Ev")
        check(all(any(b in name for name in undefined) for b in
                  ("ComponentConfig20apply_overrides_from", "ComponentConfig12inherit_from", "ComponentConfigC1Ev")) and
              not any(b in name for b in bodies for name in defined),
              "the compiled game object references the bodies, defines none",
              "\n".join(sorted(n for n in defined
                                if any(b in n for b in bodies))))
        check(all(any(b in name for name in plain_defined) for b in bodies),
              "the header-only object still carries them")

    if failures:
        print(f"compiled component_config: {len(failures)} failure(s)")
        return 1
    print("compiled component_config: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

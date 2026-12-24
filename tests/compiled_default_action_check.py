#!/usr/bin/env python3
"""DefaultAction bridge: drift, answers, suppression, granularity."""

import argparse
import os
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
from compiled_library_check import check, failures, run

# Optional headers excluded: library mustn't force them on games.
HEADERS = ["systems", "rendering", "tooltip", "utilities"]
UNITS = ["ui_default_systems", "ui_default_setup", "ui_default_keymap",
         "ui_default_render",
         "ui_default_render_bridge", "ui_default_render_imm",
         "ui_default_render_batched"]
DEFAULT = "afterhours::ui::DefaultAction"

DEFAULT_SOURCE = r'''
// One DefaultAction app on the none backend, which records draws. The
// modes are the registrations an app can choose between, in separate
// processes because setup creates permanent singletons: immediate,
// batched, the split layout/post-layout loop, and the system lists on
// their own. Every number printed has to be the same compiled and
// header-only, and the program refuses a frame that drew nothing.

#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/ui.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static EntityID button_id = -1;
static EntityID panel_id = -1;
static int build_calls = 0;

struct BuildUI : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    build_calls++;
    auto [left, right] = hsplit(ctx, mk(entity), {pixels(200), expand(1.f)});
    auto b = button(ctx, mk(left.ent(), 0), "Click Me");
    button_id = b.id();
    panel_id = right.id();
  }
};

static float width_after_layout = 0.f;
static std::size_t draws_after_layout = 999;

struct BetweenLayoutAndInput : System<> {
  void once(float) override {
    if (button_id == -1)
      return;
    width_after_layout =
        UICollectionHolder::getEntityForIDEnforce(button_id)
            .get<UIComponent>()
            .rect()
            .width;
    draws_after_layout = draw_calls().size();
  }
};

static Rectangle rect_of(EntityID id) {
  return UICollectionHolder::getEntityForIDEnforce(id)
      .get<UIComponent>()
      .rect();
}

static void ensure_input() {
  set_measure_text_fn([](const char *text, float font_size, float) {
    return Vector2Type{
        static_cast<float>(std::string_view(text ? text : "").size()) *
            font_size * 0.5f,
        font_size};
  });
  if (!EntityHelper::has_singleton<input::InputCollector>())
    input::add_singleton_components(EntityHelper::createEntity(),
                                    ui::default_keymap<DefaultAction>());
}

static int summarize(const char *mode) {
  if (button_id == -1 || panel_id == -1)
    return 1;
  const Rectangle button = rect_of(button_id);
  const Rectangle panel = rect_of(panel_id);
  int texts = 0;
  std::string drawn_text;
  for (const auto &call : draw_calls()) {
    if (call.op == "text") {
      texts++;
      drawn_text += call.text;
      drawn_text += "|";
    }
  }
  const auto keymap = ui::default_keymap<DefaultAction>();
  std::printf("%s builds=%d button=%.2f,%.2f,%.2f,%.2f panel=%.2f,%.2f "
              "draws=%zu texts=%d text=%s keys=%zu press=%zu layout=%.2f/%zu\n",
              mode, build_calls, button.x, button.y, button.width,
              button.height, panel.width, panel.height, draw_calls().size(),
              texts, drawn_text.c_str(), keymap.size(),
              keymap.at(static_cast<int>(DefaultAction::WidgetPress)).size(),
              width_after_layout, draws_after_layout);
  return build_calls > 0 && button.width > 0.f && button.height > 0.f &&
                 !draw_calls().empty() && texts > 0
             ? 0
             : 1;
}

static int systems_mode() {
  SystemManager systems;
  ui::enforce_singletons<DefaultAction>(systems);
  auto layout = ui::make_layout_systems<DefaultAction>();
  auto post = ui::make_post_layout_systems<DefaultAction>();
  HandleSelectableText<DefaultAction> selectable;
  std::printf("systems layout=%zu post=%zu selectable=%.*s\n", layout.size(),
              post.size(), static_cast<int>(selectable.name().size()),
              selectable.name().data());
  for (const auto &system : layout)
    std::printf("  layout %.*s\n", static_cast<int>(system->name().size()),
                system->name().data());
  for (const auto &system : post)
    std::printf("  post %.*s\n", static_cast<int>(system->name().size()),
                system->name().data());
  return !layout.empty() && !post.empty() ? 0 : 1;
}

int main(int argc, char **argv) {
  const char *mode = argc > 1 ? argv[1] : "imm";
  if (std::strcmp(mode, "systems") == 0)
    return systems_mode();

  ensure_input();
  SystemManager systems;
  if (std::strcmp(mode, "split") == 0) {
    Entity &root = init_ui_plugin<DefaultAction>();
    if (!EntityHelper::has_singleton<
            window_manager::ProvidesCurrentResolution>())
      window_manager::add_singleton_components(root, {800, 600}, 60);
    ui::register_before_ui_updates<DefaultAction>(systems);
    systems.register_update_system(std::make_unique<BuildUI>());
    ui::register_layout_systems<DefaultAction>(systems);
    systems.register_update_system(std::make_unique<BetweenLayoutAndInput>());
    ui::register_post_layout_systems<DefaultAction>(systems);
    ui::register_render_systems<DefaultAction>(systems);
    auto &entities = EntityHelper::get_entities_for_mod();
    systems.fixed_tick_all(entities, 1.f / 60.f);
    systems.tick_all(entities, 1.f / 60.f);
    EntityHelper::cleanup();
    if (width_after_layout <= 0.f || draws_after_layout != 0)
      return 1;
    systems.render_all(1.f / 60.f);
    return summarize(mode);
  }

  ui::setup_with_resolution<>(systems, {800, 600},
                              std::make_unique<BuildUI>());
  if (std::strcmp(mode, "batched") == 0)
    ui::register_batched_render_systems<DefaultAction>(systems);
  else if (std::strcmp(mode, "imm") == 0)
    ui::register_render_systems<DefaultAction>(systems);
  else
    return 2;
  systems.run(1.f / 60.f);
  clear_draw_calls();
  systems.run(1.f / 60.f);
  return summarize(mode);
}'''

CUSTOM_SOURCE = r'''
// The same app with a game's own action enum. Nothing about it is in
// the library: the systems, the bridge and the renderer instantiate
// from the headers, in compiled mode exactly as header-only.

#include <cstdio>
#include <string>
#include <string_view>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/ui.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

// The UI vocabulary fused with a game's own actions, in a different order
// from DefaultAction, so nothing can pass by being the same enum under
// another name.
enum struct GameAction {
  None,
  Jump,
  Pause,
  WidgetPress,
  WidgetNext,
  WidgetBack,
  WidgetMod,
  WidgetLeft,
  WidgetRight,
  WidgetUp,
  WidgetDown,
  MenuBack,
  TextBackspace,
  TextCopy,
  TextCut,
  TextDelete,
  TextDeleteWordBack,
  TextDeleteWordForward,
  TextDeleteLineBack,
  TextDeleteLineForward,
  TextEnd,
  TextHome,
  TextPaste,
  TextRedo,
  TextSelectAll,
  TextSelectLeft,
  TextSelectRight,
  TextUndo,
  TextWordLeft,
  TextWordRight,
};

static EntityID button_id = -1;
static int build_calls = 0;

struct BuildUI : System<UIContext<GameAction>> {
  void for_each_with(Entity &entity, UIContext<GameAction> &ctx,
                     float) override {
    build_calls++;
    auto [left, right] = hsplit(ctx, mk(entity), {pixels(200), expand(1.f)});
    (void)right;
    button_id = button(ctx, mk(left.ent(), 0), "Jump").id();
  }
};

int main() {
  set_measure_text_fn([](const char *text, float font_size, float) {
    return Vector2Type{
        static_cast<float>(std::string_view(text ? text : "").size()) *
            font_size * 0.5f,
        font_size};
  });
  auto keymap = ui::default_keymap<GameAction>();
  keymap[static_cast<int>(GameAction::Jump)] = {keys::SPACE};
  input::add_singleton_components(EntityHelper::createEntity(), keymap);

  SystemManager systems;
  ui::setup_with_resolution<GameAction>(systems, {800, 600},
                                        std::make_unique<BuildUI>());
  ui::register_render_systems<GameAction>(systems);
  systems.run(1.f / 60.f);
  clear_draw_calls();
  systems.run(1.f / 60.f);

  if (button_id == -1)
    return 1;
  const Rectangle button =
      UICollectionHolder::getEntityForIDEnforce(button_id)
          .get<UIComponent>()
          .rect();
  int texts = 0;
  for (const auto &call : draw_calls())
    if (call.op == "text")
      texts++;
  std::printf("custom builds=%d button=%.2f,%.2f,%.2f,%.2f draws=%zu "
              "texts=%d keys=%zu jump=%zu\n",
              build_calls, button.x, button.y, button.width, button.height,
              draw_calls().size(), texts, keymap.size(),
              keymap.at(static_cast<int>(GameAction::Jump)).size());
  return build_calls == 2 && button.width > 0.f && !draw_calls().empty() &&
                 texts > 0
             ? 0
             : 1;
}'''

# Other renderer has no business in executable.
RENDERER_SOURCE = r'''
#include <cstdio>
#include <afterhours/ah.h>
#include <afterhours/src/plugins/ui.h>
int main() {
  afterhours::ui::@@RENDERER@@<afterhours::ui::DefaultAction> renderer;
  std::printf("@@NAME@@ derived=%d\n", renderer.include_derived_children);
  return renderer.include_derived_children ? 0 : 1;
}
'''

SETUP_SOURCE = r'''
#include <cstdio>
#include <afterhours/ah.h>
#include <afterhours/src/plugins/ui.h>
using namespace afterhours;
int main() {
  input::add_singleton_components(
      EntityHelper::createEntity(), ui::default_keymap<ui::DefaultAction>());
  SystemManager systems;
  Entity &root = ui::setup_with_resolution<>(systems, {800, 600});
  systems.run(1.f / 60.f);
  const auto rect = root.get<ui::UIComponent>().rect();
  std::printf("setup root=%.2f,%.2f draws=%zu\n", rect.width, rect.height,
              draw_calls().size());
  return rect.width > 0.f && draw_calls().empty() ? 0 : 1;
}
'''

SOURCES = {
    "default": DEFAULT_SOURCE,
    "custom": CUSTOM_SOURCE,
    "imm_only": RENDERER_SOURCE.replace("@@RENDERER@@", "RenderImm")
                                .replace("@@NAME@@", "imm"),
    "batched_only": RENDERER_SOURCE.replace("@@RENDERER@@", "RenderBatched")
                                    .replace("@@NAME@@", "batched"),
    "setup_only": SETUP_SOURCE,
}

# Backend only in config; non-default limit pins Entity size.
CONFIG = """
#define AFTER_HOURS_USE_NONE 1
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 43
"""

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_LIB_GROUPS := core ui
AH_COMMON_FLAGS := -isystem $(CURDIR)/include -isystem $(AH_ROOT)/vendor \\
\t{include} -DFMT_HEADER_ONLY
CXX := {cxx}
PROGRAMS := {programs}
all: $(PROGRAMS)
include $(AH_ROOT)/tools/afterhours_lib.mk
%.o: %.cpp
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@
$(PROGRAMS): %: %.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)
\t$(CXX) $^ -o $@
-include $(addsuffix .o.d,$(PROGRAMS))
"""


def lists():
    """The closed set as the headers and the units each state it."""
    headers = "\n".join((ROOT / f"src/plugins/ui/{name}.h").read_text()
                        for name in HEADERS)
    units = "\n".join((ROOT / f"src/lib/{name}.cpp").read_text()
                      for name in UNITS)
    defined = set(re.findall(
        r"template\s*<typename InputAction[^>]*>\s*struct\s+(\w+)", headers))
    declared = set(re.findall(r"extern template struct (\w+)<DefaultAction",
                              headers))
    instantiated = set(re.findall(r"^template struct (\w+)<DefaultAction",
                                  units, re.M))
    functions = set(re.findall(
        r"extern template (?!struct )[^;]*?(\w+)<DefaultAction>\(",
        headers, re.S))
    built = set(re.findall(
        r"^template (?!struct )[^;]*?(\w+)<DefaultAction>\(",
        units, re.M | re.S))
    return defined, declared, instantiated, functions, built


def check_lists():
    defined, declared, instantiated, functions, built = lists()
    manifest = (ROOT / "tools/afterhours_lib_sources.txt").read_text()
    check(len(defined) >= 32 and "RenderImm" in defined and
          "HandleClicks" in defined,
          f"the headers state a closed set ({len(defined)} systems)",
          str(sorted(defined)))
    check(defined == declared,
          "every system is declared extern, and nothing else is",
          f"only defined {sorted(defined - declared)}, "
          f"only declared {sorted(declared - defined)}")
    check(defined == instantiated,
          "every system is instantiated in a library unit",
          f"only defined {sorted(defined - instantiated)}, "
          f"only instantiated {sorted(instantiated - defined)}")
    check(len(functions) >= 11 and functions == built,
          f"every setup function is instantiated ({len(functions)})",
          f"declared {sorted(functions)}, built {sorted(built)}")
    # Pack is part of type: no closed set.
    check(not functions & {"setup", "setup_with_resolution", "run",
                           "register_render_systems_after_ui",
                           "register_batched_render_systems_after_ui"},
          "no variadic setup or run pretends to be closed",
          str(sorted(functions)))
    check(all(f"ui src/lib/{unit}.cpp" in manifest for unit in UNITS),
          "the manifest lists every unit in the ui group", manifest)
    return defined, functions


def symbols(path):
    """(type, demangled name) from nm, on either nm spelling."""
    rows = []
    for line in run(["nm", "-C", str(path)]).stdout.splitlines():
        match = re.match(r"^(?:[0-9a-fA-F]+\s+)?([A-Za-z])\s+(.+)$",
                         line.strip())
        if match:
            rows.append((match.group(1), match.group(2)))
    return rows


def bodies(rows, name, action=DEFAULT):
    """Defined members minus implicit ctor/dtor; vtable separate."""
    member = re.compile(
        rf"afterhours::ui::{name}<{re.escape(action)}[^>]*>::")
    return [symbol for kind, symbol in rows
            if kind != "U" and member.search(symbol)
            and not re.search(rf"::~?{name}\(", symbol)]


def vtables(rows, name, action=DEFAULT):
    return [symbol for kind, symbol in rows if kind != "U" and
            symbol.startswith(f"vtable for afterhours::ui::{name}<{action}")]


def build(work, args):
    (work / "include").mkdir(parents=True)
    (work / "include/afterhours").symlink_to(ROOT)
    (work / "afterhours_config.h").write_text(CONFIG)
    for name, source in SOURCES.items():
        (work / f"{name}.cpp").write_text(source)
    include = f"-isystem {args.include}" if args.include else ""
    (work / "Makefile").write_text(MAKEFILE.format(
        root=ROOT, cxx=args.cxx, include=include,
        programs=" ".join(SOURCES)))
    built = run(["make", "-j2"], cwd=work)
    check(built.returncode == 0,
          "the glue builds the UI library and five apps against it",
          built.stdout + built.stderr)
    if built.returncode != 0:
        return False

    archive = work / "build/afterhours/libafterhours.a"
    members = run(["ar", "t", str(archive)]).stdout
    check(all(f"{unit}.cpp.o" in members for unit in UNITS),
          "the archive holds every DefaultAction unit", members)
    library = [line for line in built.stdout.splitlines()
               if "/obj/src/lib/ui_default_" in line and " -c " in line]
    check(len(library) == len(UNITS) and
          all("-O2 -gline-tables-only" in line for line in library),
          "the systems are built at -O2, once", built.stdout[-3000:])
    return True


def header_only(work, args, name):
    """The same source, same config, no AH_COMPILED and nothing to link."""
    flags = [args.cxx, "-std=c++20", "-O0", "-g",
             "-isystem", str(work / "include"),
             "-isystem", str(ROOT / "vendor")]
    if args.include:
        flags += ["-isystem", args.include]
    flags += ["-DFMT_HEADER_ONLY", "-I", str(work),
              '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
    object_path = work / f"{name}-header.o"
    compiled = run(flags + ["-c", str(work / f"{name}.cpp"),
                            "-o", str(object_path)])
    linked = (run([args.cxx, str(object_path), "-o",
                   str(work / f"{name}-header")])
              if compiled.returncode == 0 else compiled)
    check(compiled.returncode == 0 and linked.returncode == 0,
          f"{name} still builds header-only, with nothing to link",
          compiled.stderr + linked.stderr)
    return compiled.returncode == 0 and linked.returncode == 0


def same_answers(work):
    cases = [(f"DefaultAction {m}", ["default", m], ["default-header", m])
              for m in ["imm", "batched", "split", "systems"]]
    cases.append(("a custom action enum", ["custom"], ["custom-header"]))
    for label, compiled_argv, plain_argv in cases:
        compiled = run([str(work / compiled_argv[0])] + compiled_argv[1:])
        plain = run([str(work / plain_argv[0])] + plain_argv[1:])
        check(compiled.returncode == 0 and plain.returncode == 0 and
              compiled.stdout == plain.stdout,
              f"{label}: compiled and header-only agree",
              compiled.stdout + compiled.stderr + "---\n" + plain.stdout)
    for name in ["imm_only", "batched_only", "setup_only"]:
        done = run([str(work / name)])
        check(done.returncode == 0, f"{name} runs",
              done.stdout + done.stderr)

def check_symbols(work, systems, functions):
    archive = symbols(work / "build/afterhours/libafterhours.a")
    missing = [name for name in sorted(systems) if not vtables(archive, name)]
    check(not missing, "the archive defines a vtable for every system",
          f"missing {missing}")
    missing = [name for name in sorted(functions)
               if not any(kind != "U" and
                          f"::{name}<{DEFAULT}>(" in symbol
                          for kind, symbol in archive)]
    check(not missing, "the archive defines every setup function",
          f"missing {missing}")

    unit = symbols(work / "default.o")
    left = {name: bodies(unit, name)[:2] for name in sorted(systems)
            if bodies(unit, name) or vtables(unit, name)}
    check(not left,
          "the compiled app unit defines no DefaultAction system body",
          str(left))
    called = [name for name in sorted(functions)
              if any(kind == "U" and f"::{name}<{DEFAULT}>(" in symbol
                     for kind, symbol in unit)]
    # All functions called, or check describes empty app.
    check(called == sorted(functions),
          "and calls every one of them in the archive",
          f"called {called}")

    plain = symbols(work / "default-header.o")
    check(all(bodies(plain, name) for name in
              ["RenderImm", "RenderBatched", "HandleClicks",
               "UIPluginPostUpdateBridge"]),
          "header-only defines them in the app unit, as it always did")

    for label, path in [("compiled", work / "custom.o"),
                        ("header-only", work / "custom-header.o")]:
        custom = symbols(path)
        check(all(bodies(custom, name, "GameAction") for name in
                  ["RenderImm", "HandleClicks", "UIPluginPostUpdateBridge"]),
              f"a custom enum instantiates its own systems, {label}")
        check(not any(bodies(custom, name) for name in systems),
              f"and no DefaultAction system comes with it, {label}")

    setup = symbols(work / "setup_only")
    for binary, wanted, unwanted, label in [
            ("imm_only", "RenderImm", "RenderBatched", "immediate"),
            ("batched_only", "RenderBatched", "RenderImm", "batched")]:
        found = symbols(work / binary)
        check(bodies(found, wanted) and not bodies(found, unwanted) and
              not bodies(found, "UIPluginRenderBridge"),
              f"constructing the {label} renderer links only that one")
    # Keymap unit must not reach a system.
    keymap = symbols(work / "build/afterhours/obj/src/lib/"
                     "ui_default_keymap.cpp.o")
    check(any(kind != "U" and f"::default_keymap<{DEFAULT}>(" in symbol
              for kind, symbol in keymap) and
          not any(f"::{name}<{DEFAULT}" in symbol
                  for _, symbol in keymap for name in systems),
          "the keymap a custom enum also calls reaches no system")
    check(bodies(setup, "HandleClicks") and
          not bodies(setup, "RenderImm") and
          not bodies(setup, "RenderBatched") and
          not bodies(setup, "RenderTooltip"),
          "setting the UI up without rendering links no renderer")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--include", default="",
                        help="where fmt lives, as the tests Makefile found it")
    args = parser.parse_args()

    systems, functions = check_lists()
    with tempfile.TemporaryDirectory(prefix="afterhours-default-") as tmp:
        work = Path(tmp)
        if build(work, args):
            # Both builds even if first fails.
            built = [header_only(work, args, name)
                     for name in ["default", "custom"]]
            if all(built):
                same_answers(work)
                check_symbols(work, systems, functions)

    if failures:
        print(f"compiled DefaultAction: {len(failures)} failure(s)")
        return 1
    print("compiled DefaultAction: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

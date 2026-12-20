#!/usr/bin/env python3
"""Run the same ECS compiled and header-only, and require agreement.

The entity, query, system and session tests are where the ECS is tested.
This is where the move is: a core game built through
tools/afterhours_lib.mk, its own unit at -O0 creating entities, querying
them, running systems in stages and groups, and taking a collection through
handles, an index, a level scope, cleanup, a replace and a session reset,
and the same source header-only. The answers have to match byte for byte,
and the compiled game object has to reference the moved bodies rather than
carry them, because a move that only compiles is the failure this invites:
a body nobody linked, or a header that quietly kept it.

The config turns profiling on, so the timing arm of the manager's profile
scope is the one that gets compiled, and sets 192 components so the config
has to reach the library unit for Entity to be the same type on both sides.

    python3 tests/compiled_ecs_check.py [--cxx clang++]
"""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

# Bodies rather than one entry point: creation and pooling, merge, handles
# and a stale one, a secondary index and its invalidation, membership lists
# through both a query and the collection, a singleton, stages, groups, a
# gated system's lifecycle, fixed ticks, the const render pass, a profile
# hook reading demangled names, level-scope destruction, the id a cleanup
# hands back, a wholesale replace, a session reset, and Entity's special
# members. Answers are printed, not asserted against numbers written here:
# the ECS tests own what the answer should be, this owns the two modes
# giving the same one.
MAIN = r'''
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "src/ecs.h"

using namespace afterhours;

struct Position : BaseComponent {
  float x = 0.f;
  float y = 0.f;
};
struct Velocity : BaseComponent {
  float x = 0.f;
  float y = 0.f;
};
struct Health : BaseComponent {
  int hp = 0;
};
struct Child : BaseComponent {
  EntityHandle parent{EntityHandle::invalid()};
};
struct Clock : BaseComponent {
  int ticks = 0;
};

std::vector<std::string> &order() {
  static std::vector<std::string> v;
  return v;
}

// Unnamed on purpose: the profile hook has to get its name from demangling.
struct MoveSystem : System<Position, Velocity> {
  void for_each_with(Entity &, Position &p, Velocity &v, float dt) override {
    p.x += v.x * dt;
    p.y += v.y * dt;
  }
};

struct GatedSystem : System<Health> {
  bool *open;
  int *events;
  GatedSystem(bool *o, int *e) : open(o), events(e) {}
  bool should_run(const float) const override { return *open; }
  void on_activate(const float) const override { events[0]++; }
  void on_deactivate(const float) const override { events[1]++; }
  void for_each_with(Entity &, Health &h, float) override {
    h.hp += 1;
    events[2]++;
  }
};

struct DrawSystem : System<Position> {
  int *counts;
  explicit DrawSystem(int *c) : counts(c) {}
  void for_each_with(Entity &, Position &, float) override { counts[0]++; }
  void for_each_with(const Entity &, const Position &, float) const override {
    counts[1]++;
  }
};

void show_entities(const char *what, const Entities &entities) {
  std::printf("%-14s %zu:", what, entities.size());
  for (const auto &e : entities) {
    if (!e) {
      std::printf(" null");
      continue;
    }
    std::printf(" %d", e->id);
    if (e->has<Position>())
      std::printf("(%.2f,%.2f)", e->get<Position>().x, e->get<Position>().y);
    if (e->has<Health>())
      std::printf("[hp %d]", e->get<Health>().hp);
  }
  std::printf("\n");
}

int main() {
  // The default collection and a manager, the way a game loop uses them.
  Clock &clock = EntityHelper::add_singleton<Clock>();
  for (int i = 0; i < 6; i++) {
    Entity &e = EntityHelper::createEntity();
    e.addComponent<Position>().x = static_cast<float>(i);
    if (i % 2 == 0)
      e.addComponent<Velocity>().x = 2.f;
    if (i % 3 == 0)
      e.addComponent<Health>().hp = 10 + i;
  }
  Entity &keep = EntityHelper::createPermanentEntity();
  keep.addComponent<Health>().hp = 99;
  EntityHelper::merge_entity_arrays();
  const EntityHandle keep_handle = EntityHelper::handle_for(keep);
  std::printf("singleton %d clock %d handle %u/%u resolve %d id %d\n",
              EntityHelper::has_singleton<Clock>(), clock.ticks,
              keep_handle.slot, keep_handle.gen,
              static_cast<int>(EntityHelper::resolve(keep_handle).asE().id),
              static_cast<int>(EntityHelper::getEntityForID(keep.id).asE().id));
  std::printf("query pos %zu pos+vel %zu health %zu take %zu refs %zu\n",
              EntityQuery<>().whereHasComponent<Position>().gen_count(),
              EntityQuery<>().whereHasComponent<Position, Velocity>().gen_count(),
              EntityQuery<>().whereHasComponent<Health>().gen_count(),
              EntityQuery<>().whereHasComponent<Position>().take(2).gen().size(),
              EntityHelper::get_ref_entities().size());

  std::vector<std::string> profile;
  SystemManager::set_profile_hook(SystemProfileHook{
      [&](std::string_view n, SystemPhase p) {
        profile.push_back("begin " + std::string(n) + " " +
                          std::to_string(static_cast<int>(p)));
      },
      [&](std::string_view n, SystemPhase p, int count) {
        profile.push_back("end " + std::string(n) + " " +
                          std::to_string(static_cast<int>(p)) + " " +
                          std::to_string(count));
      }});

  bool open = true;
  int events[3] = {0, 0, 0};
  int draws[2] = {0, 0};
  SystemManager sm;
  sm.fixed_tick_rate = 0.25f;
  sm.register_system(Stage::PreUpdate,
                     [](float) { order().push_back("pre"); });
  sm.register_update_system(std::make_unique<MoveSystem>(), "world");
  sm.register_update_system(std::make_unique<GatedSystem>(&open, events),
                            "world");
  sm.register_system(Stage::PostUpdate,
                     [](float) { order().push_back("post"); }, "world");
  sm.register_fixed_update_system([&](float dt) {
    clock.ticks++;
    order().push_back("fixed " + std::to_string(dt));
  });
  sm.register_render_system(std::make_unique<DrawSystem>(draws));
  sm.register_system(Stage::OverlayRender,
                     [](float) { order().push_back("overlay"); });
  std::printf("groups world %zu enabled %d missing %d\n",
              sm.systems_in_group("world").size(), sm.group_enabled("world"),
              sm.group_enabled("nope"));
  for (std::string_view n : sm.systems_in_group("world"))
    std::printf("  in world: %.*s\n", static_cast<int>(n.size()), n.data());

  sm.run(0.5f);
  show_entities("after run", EntityHelper::get_entities());
  std::printf("clock %d events %d %d %d draws %d %d frame %llu\n", clock.ticks,
              events[0], events[1], events[2], draws[0], draws[1],
              static_cast<unsigned long long>(SystemManager::frame_count()));

  open = false;
  sm.tick(EntityHelper::get_entities_for_mod(), 0.5f);
  sm.set_group_enabled("world", false);
  sm.tick(EntityHelper::get_entities_for_mod(), 0.5f);
  sm.set_group_enabled("world", true);
  open = true;
  sm.tick_all(EntityHelper::get_entities_for_mod(), 0.5f);
  show_entities("after gates", EntityHelper::get_entities());
  std::printf("events %d %d %d order:", events[0], events[1], events[2]);
  for (const std::string &s : order())
    std::printf(" %s", s.c_str());
  std::printf("\nprofile %zu\n", profile.size());
  for (const std::string &s : profile)
    std::printf("  %s\n", s.c_str());
  SystemManager::set_profile_hook(SystemProfileHook{});

  int walked = 0;
  EntityHelper::forEachEntity([&](Entity &) {
    walked++;
    return walked == 3 ? EntityHelper::ForEachFlow::Break
                       : EntityHelper::ForEachFlow::NormalFlow;
  });
  std::printf("forEach broke at %d shared %d\n", walked,
              static_cast<int>(
                  EntityHelper::getEntityAsSharedPtr(keep)->id));

  // An independent collection: pool, handles, an index, membership, a level
  // scope, cleanup and the id it hands back, a wholesale replace, a session.
  {
    EntityCollection ec;
    ec.reserve_entities(4);
    std::printf("pool %zu\n", ec.pool_size());
    Entity &parent = ec.createEntity();
    ec.cleanup();
    const EntityHandle ph = ec.handle_for(parent);
    for (int i = 0; i < 4; i++) {
      Entity &e = ec.createEntity();
      e.addComponent<Child>().parent = ph;
      e.addComponent<Health>().hp = i;
      if (i < 2)
        e.addComponent<Position>().x = static_cast<float>(i * 10);
    }
    ec.cleanup();
    ec.add_index<Child>([](const Child &c) { return c.parent; });
    std::printf("indexed %zu membership health %zu both %zu stats %zu %zu %zu\n",
                ec.indexed<Child>(ph).size(),
                ec.membership_for(components::get_type_id<Health>()).size(),
                ec.membership_candidates({components::get_type_id<Health>(),
                                          components::get_type_id<Position>()})
                    .size(),
                EntityCollection::stats().index_rebuilds,
                EntityCollection::stats().membership_rebuilds,
                EntityCollection::stats().membership_candidates);
    ec.invalidate_indexes();
    std::printf("reindexed %zu fresh %d\n", ec.indexed<Child>(ph).size(),
                ec.indexes_are_fresh());

    ec.activate_level_scope(42);
    Entity &level_a = ec.createEntity();
    level_a.addComponent<Health>().hp = 1;
    Entity &level_b = ec.createEntity();
    level_b.addComponent<Health>().hp = 2;
    const EntityID level_b_id = level_b.id;
    ec.deactivate_level_scope(42);
    ec.cleanup();
    std::printf("level current %llu count %zu destroyed %zu\n",
                static_cast<unsigned long long>(ec.current_level_scope_id()),
                ec.count_level_scope_entities(42),
                ec.destroy_level_scope_entities(42));
    show_entities("after level", ec.get_entities());
    // The freed id comes back off the process-wide list, and the pooled
    // entity with it, cleared.
    Entity &again = ec.createEntity();
    std::printf("reused id %d was %d pool %zu free ids %zu clean %d\n",
                again.id, level_b_id, ec.pool_size(),
                EntityCollection::free_id_count(),
                static_cast<int>(!again.has<Health>()));
    ec.cleanup();
    const EntityHandle again_handle = ec.handle_for(again);
    ec.markIDForCleanup(again.id);
    ec.cleanup();
    std::printf("stale handle %d lookup %d\n",
                static_cast<int>(ec.resolve(again_handle).has_value()),
                static_cast<int>(ec.getEntityForID(again.id).has_value()));

    Entities replacement = ec.get_entities();
    replacement.pop_back();
    ec.replace_all_entities(replacement);
    show_entities("replaced", ec.get_entities());
    std::printf("handle after replace %d\n",
                static_cast<int>(ec.resolve(ec.handle_for(parent)).asE().id));

    const std::uint64_t before = ec.session_generation();
    ec.reset_for_new_session();
    std::printf("session %llu to %llu entities %zu pool %zu\n",
                static_cast<unsigned long long>(before),
                static_cast<unsigned long long>(ec.session_generation()),
                ec.get_entities().size(), ec.pool_size());
    Entity &fresh = ec.createEntity();
    fresh.addComponent<Position>();
    ec.cleanup();
    ec.delete_all_entities(false);
    std::printf("deleted %zu\n", ec.get_entities().size());
  }

  // Special members and the cleanup walk, directly.
  {
    Entity e;
    e.addComponent<Position>().x = 7.f;
    e.addComponent<Health>().hp = 3;
    const EntityID id = e.id;
    Entity moved(std::move(e));
    std::printf("moved %d was %d pos %.1f\n", moved.id, id,
                moved.get<Position>().x);
    moved.recycle(1234);
    std::printf("recycled %d pos %d health %d gen %zu\n", moved.id,
                static_cast<int>(moved.has<Position>()),
                static_cast<int>(moved.has<Health>()),
                static_cast<std::size_t>(component_generation<Position>() > 0 ? 1 : 0));
  }
  std::printf("sizeof Entity %zu EntityCollection %zu SystemManager %zu\n",
              sizeof(Entity), sizeof(EntityCollection), sizeof(SystemManager));
  return 0;
}
'''

CONFIG = """
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTERHOURS_ENABLE_PROFILING 1
#define AFTER_HOURS_CONFIG_ID 36
"""

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_COMMON_FLAGS := -I$(AH_ROOT) -isystem $(AH_ROOT)/vendor
AH_LIB_GROUPS := core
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
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="afterhours-ecs-") as tmp:
        work = Path(tmp)
        (work / "main.cpp").write_text(MAIN)
        (work / "afterhours_config.h").write_text(CONFIG)
        (work / "Makefile").write_text(
            MAKEFILE.format(root=ROOT, cxx=args.cxx))

        built = run(["make", "-j2"], cwd=work)
        check(built.returncode == 0,
              "the glue builds core, and the game links the ECS",
              built.stdout + built.stderr)
        if built.returncode != 0:
            return 1
        unit = [line for line in built.stdout.splitlines()
                if "/obj/src/lib/ecs.cpp.o" in line and " -c " in line]
        check(len(unit) == 1 and "-O2 -gline-tables-only" in unit[0],
              "the ECS is one library object at -O2 -gline-tables-only",
              built.stdout)
        members = run(["ar", "t",
                       str(work / "build/afterhours/libafterhours.a")]).stdout
        check("ecs" in members and "config_check" not in members,
              "the archive holds it, and not the game-side check", members)
        again = run(["make", "-j2"], cwd=work)
        check(again.returncode == 0 and " -c " not in again.stdout,
              "a second make compiles nothing", again.stdout + again.stderr)

        common = [args.cxx, "-std=c++20", "-O0", "-g", "-I", str(ROOT),
                  "-isystem", str(ROOT / "vendor"),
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
              "after gates" in compiled.stdout,
              "compiled and header-only run byte for byte the same",
              compiled.stdout + "---\n" + plain.stdout)
        print("".join("    " + line
                      for line in compiled.stdout.splitlines(True)))

        # The point of the move, checked rather than assumed: the game unit
        # references the moved bodies and defines none of them, while the
        # header-only unit defines them.
        undefined, defined = symbols(work / "game.o")
        _, plain_defined = symbols(work / "plain.o")
        bodies = ("EntityCollection19merge_entity_arrays", "SystemManager3run", "detail13demangle_type", "EntityCollection21membership_candidates", "detail15alloc_entity_id")
        check(all(any(b in name for name in undefined) for b in
                  ("EntityCollection19merge_entity_arrays", "SystemManager3run", "EntityCollection21membership_candidates")) and
              not any(b in name for b in bodies for name in defined),
              "the compiled game object references the bodies, defines none",
              "\n".join(sorted(n for n in defined
                                if any(b in n for b in bodies))))
        check(all(any(b in name for name in plain_defined) for b in bodies),
              "the header-only object still carries them")

    if failures:
        print(f"compiled ecs: {len(failures)} failure(s)")
        return 1
    print("compiled ecs: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

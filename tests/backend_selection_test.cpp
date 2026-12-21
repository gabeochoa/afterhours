// Backend selection, hanabi #623. This unit is itself the first case: the
// ECS core with no backend macro anywhere, which used to become a raylib
// consumer by default and now stays backend-free. The cases that are about
// a compile failing -- or a different macro set compiling -- cannot live in
// this unit, so the Makefile compiles tests/backend_probes/*.cpp first and
// records what each one did; this reads that record back rather than
// trusting that the recipe ran.
#include <afterhours/ah.h>

#include <cstdio>
#include <fstream>
#include <set>
#include <string>

static_assert(AFTER_HOURS_HAS_BACKEND == 0,
              "the ECS core selected a backend nobody asked for");
#ifdef AFTER_HOURS_USE_RAYLIB
#error "a backend-free unit is a raylib consumer again"
#endif

static int checks = 0;
static int failures = 0;
static void check(bool ok, const std::string &what) {
  ++checks;
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

int main() {
  // The core is usable, not merely includable, with no backend.
  using namespace afterhours;
  EntityCollection collection;
  struct Health : BaseComponent {
    int hp = 3;
  };
  Entity &e = collection.createEntity();
  e.addComponent<Health>();
  check(e.get<Health>().hp == 3, "ECS works backend-free");

#ifndef BACKEND_AUDIT_PATH
  check(false, "built without the probe audit; use the Makefile rule");
#else
  std::ifstream in(BACKEND_AUDIT_PATH);
  check(in.good(), "probe audit exists");
  std::set<std::string> lines;
  for (std::string line; std::getline(in, line);)
    if (!line.empty()) lines.insert(line);
  for (const char *want :
       {"drawing_no_backend: refused naming the choices",
        "font_no_backend: refused naming the choices",
        "drawing3d_no_backend: refused naming the choices",
        "graphics_no_backend: refused naming the choices",
        "ui_none: compiled",
        "legacy_raylib: compiled",
        "explicit_raylib: compiled",
        "legacy_conflict: refused naming the legacy flag"}) {
    check(lines.count(want) == 1, std::string("probe: ") + want);
  }
  check(lines.size() == 8, "no probe recorded anything extra");
#endif
  std::printf("backend_selection_test: %d/%d\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}

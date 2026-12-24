// This unit is the backend-free case; Makefile probes cover compiles.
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
  for (const char *name : {"drawing", "font", "drawing3d", "graphics"})
    check(lines.count(std::string(name) +
                      "_no_backend: refused naming the choices") == 1,
          std::string("probe: ") + name);
  for (const char *want : {"ui_none: compiled", "legacy_raylib: compiled",
                           "explicit_raylib: compiled",
                           "legacy_conflict: refused naming the legacy flag"})
    check(lines.count(want) == 1, std::string("probe: ") + want);
  check(lines.size() == 8, "no probe recorded anything extra");
#endif
  std::printf("backend_selection_test: %d/%d\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}

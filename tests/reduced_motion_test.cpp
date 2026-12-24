#include <afterhours/src/plugins/reduced_motion.h>

#include <cstdio>
#include <string>

#if defined(__APPLE__)
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#endif

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

#if defined(__APPLE__)
// The header tells consumers to link AppKit and warns them off -lobjc alone.
// Guidance like that rots unless something keeps checking it, and this test
// binary can't check it from the inside because tests/Makefile already
// links AppKit for it. So compile a small program that includes the header
// the way a game would, once per spelling, and run what links.
//
// appearance.h rides along: same runtime C API, same trap, one framework
// smaller, and PLUGIN_API.md now makes a claim about both.
static void check_link_guidance() {
  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "afterhours-objc-link";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  {
    std::ofstream(dir / "probe.cpp") << R"(
#include "src/plugins/appearance.h"
#include "src/plugins/reduced_motion.h"
#include <objc/runtime.h>
#include <cstdio>
int main() {
  std::printf("workspace=%d defaults=%d reduced=%d appearance=%d\n",
              objc_getClass("NSWorkspace") != nullptr,
              objc_getClass("NSUserDefaults") != nullptr,
              (int)afterhours::os::reduced_motion_enabled(),
              (int)afterhours::os::appearance());
}
)";
  }

  struct Run {
    int status;
    std::string out;
  };
  auto shell = [](const std::string &cmd) {
    Run run{-1, ""};
    FILE *pipe = popen((cmd + " 2>&1").c_str(), "r");
    if (!pipe) return run;
    std::array<char, 512> buf{};
    while (std::fgets(buf.data(), static_cast<int>(buf.size()), pipe))
      run.out += buf.data();
    run.status = pclose(pipe);
    return run;
  };
  auto build = [&](const char *name, const char *flags) {
    return shell("clang++ -std=c++20 -I'" AFTERHOURS_TEST_ROOT "' '" +
                 (dir / "probe.cpp").string() + "' " + flags + " -o '" +
                 (dir / name).string() + "'");
  };
  auto has = [](const std::string &text, const char *needle) {
    return text.find(needle) != std::string::npos;
  };

  const Run bare = build("bare", "");
  check(bare.status != 0 && has(bare.out, "_objc_getClass") &&
            has(bare.out, "_objc_msgSend") &&
            has(bare.out, "_sel_registerName"),
        "with no flag at all the link fails on the Objective-C runtime");

  const Run objc = build("objc", "-lobjc");
  check(objc.status == 0, "-lobjc alone links, which is what makes it a trap");
  if (objc.status == 0) {
    const Run ran = shell("'" + (dir / "objc").string() + "'");
    check(has(ran.out, "workspace=0 defaults=0"),
          "but neither class is loaded, so both headers answer for nobody");
    check(has(ran.out, "reduced=0") && has(ran.out, "appearance=2"),
          "reduced motion reads false and appearance reads Unknown");
  }

  const Run foundation = build("foundation", "-framework Foundation");
  check(foundation.status == 0, "Foundation links");
  if (foundation.status == 0) {
    const Run ran = shell("'" + (dir / "foundation").string() + "'");
    check(has(ran.out, "workspace=0 defaults=1"),
          "Foundation carries NSUserDefaults but not NSWorkspace");
  }

  const Run appkit = build("appkit", "-framework AppKit");
  check(appkit.status == 0, "AppKit links");
  if (appkit.status == 0) {
    const Run ran = shell("'" + (dir / "appkit").string() + "'");
    check(has(ran.out, "workspace=1 defaults=1"),
          "AppKit loads both classes, so the queries are real ones");
    check(has(ran.out, afterhours::os::reduced_motion_enabled()
                           ? "reduced=1"
                           : "reduced=0"),
          "and a bare program agrees with this test about the setting");
  }

  fs::remove_all(dir, ec);
}
#endif

int main() {
  printf("Running reduced motion tests...\n\n");

  const bool first = afterhours::os::reduced_motion_enabled();
  const bool second = afterhours::os::reduced_motion_enabled();
  check(first == second, "the OS query is stable across calls");
#if defined(__APPLE__)
  check_link_guidance();
#else
  check(!first, "unsupported platforms report no reduced motion");
#endif

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}

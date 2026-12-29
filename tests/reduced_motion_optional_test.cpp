#include <afterhours/src/plugins/reduced_motion.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

static int checks = 0, failures = 0;
static void check(bool c, const char *what) {
  checks++;
  if (!c) { failures++; std::fprintf(stderr, "  FAIL: %s\n", what); }
}

// The same caller in both configurations; only the flag and link line differ.
static bool build_and_run(const std::filesystem::path &dir, const char *name,
                          const std::string &flags) {
  const auto src = dir / (std::string(name) + ".cpp");
  const auto exe = dir / name;
  std::ofstream(src) << R"(
#include "src/plugins/reduced_motion.h"
#include <cstdio>
int main() {
  std::printf("%d %d\n", afterhours::os::reduced_motion_available(),
              afterhours::os::reduced_motion_enabled());
  return 0;
}
)";
  auto root = std::filesystem::current_path();
  while (!std::filesystem::exists(root / "src/plugins/reduced_motion.h") &&
         root.has_parent_path() && root != root.parent_path())
    root = root.parent_path();
  const std::string cmd = "c++ -std=c++20 -I" + root.string() + " " + flags + " " + src.string() +
                          " -o " + exe.string() + " 2>/dev/null && " +
                          exe.string() + " > " + exe.string() + ".out";
  return std::system(cmd.c_str()) == 0;
}
static std::string output(const std::filesystem::path &dir, const char *name) {
  std::ifstream in(dir / (std::string(name) + ".out"));
  std::string s((std::istreambuf_iterator<char>(in)), {});
  return s;
}

int main() {
#if defined(__APPLE__)
  check(afterhours::os::reduced_motion_available(),
        "default build keeps reduced motion available");
#else
  check(!afterhours::os::reduced_motion_available(),
        "unsupported platforms say so instead of faking a user answer");
#endif
  const auto dir = std::filesystem::temp_directory_path() / "ah_reduced_motion";
  std::filesystem::create_directories(dir);

  check(build_and_run(dir, "off", "-DAFTER_HOURS_ENABLE_REDUCED_MOTION=0"),
        "opted-out caller compiles and links without AppKit or -lobjc");
  check(output(dir, "off") == "0 0\n",
        "opted out is visible: available=false, not a silent user false");
#if defined(__APPLE__)
  check(build_and_run(dir, "on", "-framework AppKit"),
        "default caller still links with AppKit, as today");
  check(output(dir, "on").starts_with("1 "),
        "default caller can read the OS setting");
#endif
  std::filesystem::remove_all(dir);
  std::printf("reduced_motion_optional_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}

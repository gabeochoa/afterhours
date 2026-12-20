// game_mk_test.cpp
// tools/game.mk and the Windows half of tools/mk_bundle.sh.
//
// CI has no zig, so nothing here compiles a game: each case writes a small
// consumer Makefile into a temp directory and asks make to print what it
// would run. Refusals are real make runs, and the packaging case runs the
// real script. examples/game_mk is the fixture that gets built for real.

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

struct Result {
  int status = 1;
  std::string output;
};

static Result run(const std::string &command) {
  Result result;
  FILE *pipe = popen((command + " 2>&1").c_str(), "r");
  if (!pipe)
    return result;
  std::array<char, 4096> buffer{};
  while (std::fgets(buffer.data(), static_cast<int>(buffer.size()), pipe))
    result.output += buffer.data();
  result.status = pclose(pipe);
  return result;
}

static std::string quoted(const fs::path &path) {
  return "'" + path.string() + "'";
}

static void write(const fs::path &path, const std::string &text) {
  fs::create_directories(path.parent_path());
  std::ofstream(path) << text;
}

static bool contains(const std::string &text, const std::string &needle) {
  return text.find(needle) != std::string::npos;
}

int main(int argc, char **argv) {
  (void)argc;
  std::error_code ec;
  const fs::path self = fs::weakly_canonical(fs::path(argv[0]), ec);
  const fs::path root = self.parent_path().parent_path();
  const fs::path game_mk = root / "tools" / "game.mk";
  const fs::path mk_bundle = root / "tools" / "mk_bundle.sh";
  check(fs::exists(game_mk) && fs::exists(mk_bundle),
        "tools/game.mk and tools/mk_bundle.sh are where the test expects");
  if (checks_passed != checks_run)
    return 1;

  const fs::path work = fs::temp_directory_path(ec) / "afterhours-game-mk-test";
  fs::remove_all(work, ec);
  fs::create_directories(work);

  int case_number = 0;
  auto consumer = [&](const std::string &makefile) {
    const fs::path dir = work / ("case" + std::to_string(case_number++));
    write(dir / "src" / "main.cpp", "int main() { return 0; }\n");
    write(dir / "Makefile",
          makefile + "\ninclude " + game_mk.string() + "\n");
    return dir;
  };
  auto make = [&](const fs::path &dir, const std::string &args) {
    return run("make -C " + quoted(dir) + " " + args);
  };
  const std::string sokol = "APP_NAME := demo\nBACKEND := sokol\n"
                            "APP_VERSION := 1.2.3\nBUILD_ID := abc1234\n";

  {
    auto result = make(consumer("BACKEND := sokol\n"), "-n");
    check(result.status != 0 && contains(result.output, "APP_NAME is required"),
          "a Makefile without APP_NAME fails loudly");
  }
  for (const auto &[text, needle, what] : {
           std::array<std::string, 3>{"APP_NAME := demo\nBACKEND := directx\n",
                                      "is not one of", "unknown backend"},
           {"APP_NAME := demo\nSOURCES :=\n", "SOURCES is empty",
            "empty sources"},
           {"APP_NAME := demo\nSOURCES := src/main.c\n", "only list .cpp",
            "a C file in SOURCES"},
           {"APP_NAME := demo\nPLUGINS := audio\n", "no library TU named",
            "unknown plugin"},
           {"APP_NAME := my game\n", "may only contain", "APP_NAME with a space"},
           {"APP_NAME := demo\nRESOURCES_DIR := assets\n", "does not exist",
            "a resources directory that is not there"},
       }) {
    auto result = make(consumer(text), "-n");
    check(result.status != 0 && contains(result.output, needle),
          what + " is refused: " + result.output);
  }

  {
    auto result = make(consumer(sokol), "-n");
    check(result.status == 0, "sokol desktop parses: " + result.output);
    check(contains(result.output, "clang -std=c99") &&
              contains(result.output, "vendor/yyjson/yyjson.c"),
          "yyjson compiles as C, so settings cannot lose its link");
    check(contains(result.output, "src/plugins/files.cpp") &&
              contains(result.output, "src/plugins/settings.cpp"),
          "files and settings are in the build");
    check(contains(result.output, "-DAFTER_HOURS_USE_SOKOL") &&
              contains(result.output, "-x objective-c++") &&
              contains(result.output, "-framework Metal"),
          "sokol on macOS is Metal with an Objective-C++ impl TU");
    check(contains(result.output, "AFTERHOURS_APP_NAME='\"demo\"'") &&
              contains(result.output, "AFTERHOURS_APP_VERSION='\"1.2.3\"'") &&
              contains(result.output, "AFTERHOURS_BUILD_ID='\"abc1234\"'"),
          "name, version and build id are stamped in");
    check(contains(result.output, "-Wconversion") &&
              contains(result.output, "-MD -MP -MF"),
          "the shared warning block and real depfiles are there");
    check(!contains(result.output, "raylib") && !contains(result.output, "F:/"),
          "a sokol build carries no raylib path at all");
  }

  {
    auto dir = consumer(sokol);
    auto result = make(dir, "-n TARGET=windows package");
    check(result.status == 0, "sokol Windows parses without zig installed");
    check(contains(result.output, "zig c++ -target x86_64-windows-gnu") &&
              contains(result.output, "zig cc -target x86_64-windows-gnu"),
          "Windows cross-compiles C++ and C with zig");
    check(contains(result.output, "-DAFTER_HOURS_USE_VULKAN") &&
              contains(result.output, "zig dlltool") &&
              contains(result.output, "-lole32"),
          "sokol becomes Vulkan, with the COM library files.cpp needs");
    check(contains(result.output, "output/win/demo.exe") &&
              contains(result.output, "mk_bundle.sh --platform windows") &&
              contains(result.output, "demo-1.2.3-windows.zip"),
          "packaging produces a versioned Windows zip");
    check(!contains(result.output, "-framework") &&
              !contains(result.output, "F:/"),
          "no macOS frameworks or guessed paths in the cross-compile");
    check(!contains(result.output.substr(result.output.find("AFTER_HOURS_USE_NONE"), 40),
                    "USE_VULKAN") &&
              contains(result.output, "-DAFTER_HOURS_USE_NONE"),
          "files.cpp keeps the none backend it forces on Windows");
  }

  {
    auto result = make(consumer("APP_NAME := demo\nBACKEND := raylib\n"
                                "RAYLIB_PREFIX := /opt/raylib-test\n"),
                       "-n");
    check(result.status == 0 && contains(result.output, "-DAFTER_HOURS_USE_RAYLIB") &&
              contains(result.output, "-I/opt/raylib-test/include") &&
              contains(result.output, "-framework Cocoa"),
          "raylib desktop uses the named prefix and its frameworks");
    check(!contains(result.output, "sokol_impl") && !contains(result.output, "F:/"),
          "a raylib build carries no sokol TU and no stray Windows include");
  }

  {
    auto missing = make(consumer("APP_NAME := demo\nBACKEND := raylib\n"),
                        "-n TARGET=windows");
    check(missing.status != 0 &&
              contains(missing.output, "RAYLIB_WINDOWS_DIR is required"),
          "raylib on Windows refuses to guess where raylib lives");

    auto dir = consumer("APP_NAME := demo\nBACKEND := raylib\n"
                        "RAYLIB_WINDOWS_DIR := vendor/raylib\n");
    write(dir / "vendor" / "raylib" / "libraylibdll.a", "");
    write(dir / "vendor" / "raylib" / "raylib.dll", "");
    auto result = make(dir, "-n TARGET=windows package");
    check(result.status == 0 &&
              contains(result.output, "-Ivendor/raylib") &&
              contains(result.output, "libraylibdll.a") &&
              contains(result.output, "headless_gl_windows.cpp") &&
              contains(result.output, "--extra-file vendor/raylib/raylib.dll"),
          "a vendored Windows raylib links, and its DLL ships in the package");
  }

  {
    auto none = make(consumer("APP_NAME := demo\nBACKEND := none\nPLUGINS :=\n"),
                     "-n");
    check(none.status == 0 && contains(none.output, "-DAFTER_HOURS_USE_NONE") &&
              !contains(none.output, "yyjson") &&
              !contains(none.output, "sokol_impl"),
          "PLUGINS can be empty, and nothing else sneaks in");
    auto coverage = make(consumer(sokol), "-n COVERAGE=1");
    check(coverage.status == 0 &&
              contains(coverage.output, "objs-coverage") &&
              contains(coverage.output, "-fprofile-instr-generate"),
          "coverage keeps its own object tree");
    auto bad = make(consumer(sokol), "-n COVERAGE=1 TARGET=windows");
    check(bad.status != 0 && contains(bad.output, "native only"),
          "coverage on Windows is refused");
    auto extra = make(consumer(sokol + "EXTRA_CXXFLAGS := -include-pch build/demo.pch\n"
                                       "EXTRA_OBJECT_DEPS :=\n"),
                      "-n");
    check(extra.status == 0 && contains(extra.output, "-include-pch build/demo.pch"),
          "a PCH built elsewhere composes through EXTRA_CXXFLAGS");
  }

  {
    const fs::path dir = work / "bundle";
    write(dir / "demo.exe", "exe");
    write(dir / "raylib.dll", "dll");
    write(dir / "res" / "marker.txt", "marker");
    auto result = run("bash " + quoted(mk_bundle) + " --platform windows --exe " +
                      quoted(dir / "demo.exe") + " --name demo --out " +
                      quoted(dir / "out") + " --resources " + quoted(dir / "res") +
                      " --extra-file " + quoted(dir / "raylib.dll"));
    check(result.status == 0, "mk_bundle.sh packages Windows: " + result.output);
    check(fs::exists(dir / "out" / "demo.exe") &&
              fs::exists(dir / "out" / "raylib.dll") &&
              fs::exists(dir / "out" / "resources" / "marker.txt"),
          "the exe, its DLL and resources/ land together");
    write(dir / "demo", "native");
    auto native = run("bash " + quoted(mk_bundle) + " --platform windows --exe " +
                      quoted(dir / "demo") + " --name demo");
    check(native.status != 0 && contains(native.output, "needs a .exe"),
          "a native binary cannot be zipped up for Windows");
    auto no_dll = run("bash " + quoted(mk_bundle) + " --platform windows --exe " +
                      quoted(dir / "demo.exe") + " --name demo --extra-file " +
                      quoted(dir / "absent.dll"));
    check(no_dll.status != 0 && contains(no_dll.output, "extra file not found"),
          "a missing DLL fails here, not on the player's machine");
  }

  fs::remove_all(work, ec);
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

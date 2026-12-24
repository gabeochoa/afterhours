// tools/web.mk defaults, checked by handing real fixture Makefiles to real
// make and reading what it would run.
//
// There's no emcc on the machine this was written on and there isn't one on
// CI either, so nothing here compiles wasm or clones raylib. `make -n`
// prints the recipe instead of running it, which is exactly the part this
// file owns: which paths it guessed, and which flags it put on the link
// line. Each fixture is a game Makefile of the shape the header comment
// documents, written into a temp directory with HOME pointed there too, so
// a developer's real ~/emsdk or an exported EMSDK can't change the answer.

#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

#ifndef AFTERHOURS_TEST_ROOT
#error "AFTERHOURS_TEST_ROOT must name the checkout (tests/Makefile sets it)"
#endif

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

static void write(const fs::path &path, const std::string &text) {
  fs::create_directories(path.parent_path());
  std::ofstream(path) << text;
}

struct Run {
  int status;
  std::string out;
};

static Run shell(const std::string &cmd) {
  Run run{-1, ""};
  FILE *pipe = popen((cmd + " 2>&1").c_str(), "r");
  if (!pipe) return run;
  std::array<char, 512> buf{};
  while (std::fgets(buf.data(), static_cast<int>(buf.size()), pipe))
    run.out += buf.data();
  run.status = pclose(pipe);
  return run;
}

static bool has(const std::string &haystack, const std::string &needle) {
  return haystack.find(needle) != std::string::npos;
}

int main() {
  const fs::path root = AFTERHOURS_TEST_ROOT;
  const fs::path base =
      fs::temp_directory_path() / "afterhours-web-mk-test";
  std::error_code ec;
  fs::remove_all(base, ec);
  const fs::path home = base / "home";
  fs::create_directories(home);

  int fixture_count = 0;
  // Writes a game that includes web.mk, with the caller's knobs above the
  // include, and returns its directory. The game has one source file, a
  // resources directory, and an empty libraylib.a, because make -n won't
  // print a link line for a prerequisite it can't find or build.
  auto fixture = [&](const std::string &knobs, bool with_raylib_lib = true) {
    const fs::path dir = base / ("game" + std::to_string(++fixture_count));
    write(dir / "Makefile",
          "WEB_NAME := Fixture\n"
          "WEB_SRCS := main.cpp\n"
          "OBJ_DIR := ./output\n" +
              knobs + "include " + (root / "tools/web.mk").string() + "\n"
              "\nprint-knobs:\n"
              "\t@echo EMSDK=$(EMSDK)\n"
              "\t@echo RAYLIB_WEB_SRC=$(RAYLIB_WEB_SRC)\n"
              "\t@echo EMSDK_NODE=$(EMSDK_NODE)\n");
    write(dir / "main.cpp", "int main() { return 0; }\n");
    write(dir / "resources/keep.txt", "x");
    if (with_raylib_lib) {
      // Default and overridden source trees alike end up with the archive
      // the fixture will look for; the override case passes its own path in
      // the knobs and creates it through the same file below.
      write(dir / "output/raylib-src/src/libraylib.a", "");
      write(dir / "output/raylib-src/src/Makefile", "all:\n\t@true\n");
      write(dir / "elsewhere/raylib/src/libraylib.a", "");
      write(dir / "elsewhere/raylib/src/Makefile", "all:\n\t@true\n");
    }
    return dir;
  };

  auto make = [&](const fs::path &dir, const std::string &args) {
    // env -u: an activated emsdk in the developer's shell must not leak in.
    return shell("cd '" + dir.string() +
                 "' && env -u EMSDK -u EMSCRIPTEN -u EMSDK_NODE "
                 "-u RAYLIB_WEB_SRC -u WEB_INITIAL_MEMORY HOME='" +
                 home.string() + "' make " + args);
  };

  // --- Defaults, on a machine nobody configured -----------------------------
  {
    const fs::path dir = fixture("");
    const Run knobs = make(dir, "print-knobs");
    check(knobs.status == 0, "a bare game Makefile parses");
    check(has(knobs.out, "EMSDK=" + home.string() + "/emsdk"),
          "emsdk defaults to ~/emsdk");
    check(has(knobs.out, "RAYLIB_WEB_SRC=./output/raylib-src"),
          "raylib defaults to under the build directory");
    check(!has(knobs.out, "F:/"), "no Windows drive letter survives in the defaults");

    const Run dry = make(dir, "-n web-build");
    check(dry.status == 0, "make -n web-build works with the defaults");
    check(has(dry.out, "-sINITIAL_MEMORY=134217728"),
          "the link line asks for 128 MB");
    check(!has(dry.out, "536870912"), "and not the old 512 MB");
    check(!has(dry.out, "ALLOW_MEMORY_GROWTH"),
          "memory growth stays off, because it detaches miniaudio's HEAPF32");
    check(has(dry.out, "HEAPF32"), "HEAPF32 is still exported");
    check(has(dry.out, "-sASYNCIFY -sASYNCIFY_STACK_SIZE=1048576"),
          "Asyncify stays on by default, since a blocking loop needs it");
    check(!has(dry.out, "F:/"), "the whole dry run is free of F:/");
    check(has(dry.out, "./output/raylib-src/src/libraylib.a"),
          "the link line uses the raylib under the build directory");
  }

  // --- Asyncify off, for a callback loop ------------------------------------
  {
    const fs::path dir = fixture("WEB_USE_ASYNCIFY := 0\n");
    const Run dry = make(dir, "-n web-build");
    check(dry.status == 0 && !has(dry.out, "ASYNCIFY"),
          "WEB_USE_ASYNCIFY := 0 drops Asyncify and its stack size");
    check(has(dry.out, "-sUSE_GLFW=3") && has(dry.out, "-sINITIAL_MEMORY="),
          "the rest of the link line is untouched");
  }
  {
    const fs::path dir = fixture("WEB_USE_ASYNCIFY := sometimes\n");
    const Run dry = make(dir, "-n web-build");
    check(dry.status != 0 && has(dry.out, "WEB_USE_ASYNCIFY must be 0 or 1"),
          "a typo'd WEB_USE_ASYNCIFY stops the parse instead of guessing");
  }

  // --- Everything overridden, the way the Windows box already does it -------
  {
    const fs::path dir = fixture(
        "EMSDK := F:/emsdk\n"
        "RAYLIB_WEB_SRC := ./elsewhere/raylib\n"
        "WEB_INITIAL_MEMORY := 536870912\n");
    const Run knobs = make(dir, "print-knobs");
    check(has(knobs.out, "EMSDK=F:/emsdk"), "an explicit EMSDK still wins");
    check(has(knobs.out, "RAYLIB_WEB_SRC=./elsewhere/raylib"),
          "an explicit raylib checkout still wins");
    const Run dry = make(dir, "-n web-build");
    check(has(dry.out, "-sINITIAL_MEMORY=536870912"),
          "a game that needs 512 MB can still ask for it");
    check(has(dry.out, "-I./elsewhere/raylib/src"),
          "the compile line includes the checkout it was pointed at");
    check(!has(dry.out, "git clone"),
          "and nothing tries to clone over a checkout that exists");
  }

  // --- The clone, shown rather than run -------------------------------------
  {
    const fs::path dir = fixture("", /*with_raylib_lib=*/false);
    const Run dry = make(dir, "-n output/raylib-src/src/Makefile");
    check(dry.status == 0, "the raylib checkout is a target make can name");
    check(has(dry.out, "git clone --depth 1 --branch 5.5 "
                       "https://github.com/raysan5/raylib.git "
                       "./output/raylib-src"),
          "a first build clones the pinned raylib tag, shallowly");
    check(!fs::exists(dir / "output/raylib-src"),
          "the dry run didn't actually clone anything");
  }
  {
    const fs::path dir =
        fixture("RAYLIB_WEB_VERSION := 5.0\n", /*with_raylib_lib=*/false);
    const Run dry = make(dir, "-n output/raylib-src/src/Makefile");
    check(has(dry.out, "--branch 5.0"), "the cloned tag is the game's to pick");
  }
  {
    const fs::path dir =
        fixture("WEB_AUTO_CLONE_RAYLIB := 0\n", /*with_raylib_lib=*/false);
    const Run dry = make(dir, "-n output/raylib-src/src/Makefile");
    check(has(dry.out, "WEB_AUTO_CLONE_RAYLIB is 0") &&
              !has(dry.out, "\ngit clone"),
          "with the clone off, make prints how instead of touching the network");
    const Run real = make(dir, "output/raylib-src/src/Makefile");
    check(real.status != 0 && has(real.out, "raylib web sources not found"),
          "and running that target really does fail with the instructions");
    check(!fs::exists(dir / "output/raylib-src"),
          "without leaving a directory behind");
  }

  // --- An emsdk found in the home directory ---------------------------------
  {
    // Fake the layout emsdk installs, Unix node included. em++ isn't on
    // PATH in this fixture's environment only if the developer hasn't got
    // one, so check first and say which half ran.
    write(home / "emsdk/upstream/emscripten/em++", "#!/bin/sh\n");
    write(home / "emsdk/node/22.0.0/bin/node", "");
    fs::permissions(home / "emsdk/upstream/emscripten/em++",
                    fs::perms::owner_all, ec);
    const fs::path dir = fixture("");
    const Run knobs = make(dir, "print-knobs");
    if (shell("command -v em++").status == 0) {
      std::printf("note: em++ is on PATH here, so the discovered-emsdk "
                  "check didn't run\n");
    } else {
      check(has(knobs.out,
                "EMSDK_NODE=" + home.string() + "/emsdk/node/22.0.0/bin/node"),
            "a discovered Unix emsdk points EMSDK_NODE at bin/node");
      check(!has(knobs.out, "node.exe"), "not at the Windows node.exe");
    }
  }

  fs::remove_all(base, ec);
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

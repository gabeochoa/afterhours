// effect_missing_shader_test.cpp
// A shader file that isn't there is a fallback a game plans for -- no
// shader, no CRT -- so Effect::load warns and hands back an empty effect.
// It used to error from inside the include expander, which is why toss
// checked the file existed before calling. The failure still lands in
// shader_failures(), because a renamed .fs slipping past
// expect_no_shader_failures would be a worse trade than a loud log.

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../src/graphics.h"
#include "../src/plugins/effects.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static std::vector<std::string> captured;
static int count(const std::string &needle) {
  int n = 0;
  for (const auto &l : captured)
    if (l.find(needle) != std::string::npos) n++;
  return n;
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  cfg.title = "effect missing shader test";
  files::init("effect_missing_shader_test");
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  files::init("effect_missing_shader_test");
  log_sink_fn = [](const char *level, const char *message) {
    captured.emplace_back(std::string(level) + " " + message);
  };
  g::clear_shader_failures();

  captured.clear();
  {
    auto e = effects::Effect::load("no_such_crt");
    check(!e.ok() && !e.loaded, "a missing shader gives an empty effect");
    check(e.shader.id == 0, "with no fallback program wearing its name");
    check(count("[WARN] effects: shader 'no_such_crt' not found") == 1,
          "one warning names the shader");
    check(count("[ERROR]") == 0, "and nothing errors");
    check(count("no_such_crt.fs") == 1, "the warning says where it looked");
  }
  check(g::shader_failures().size() == 1,
        "the failure is still recorded for expect_no_shader_failures");

  // A missing vertex file beside a real fragment shader is the same story.
  captured.clear();
  {
    auto e = effects::Effect::load_files(
        "blur_with_ghost_vertex",
        effects::ShaderFiles{"ghost.vs", "blur.fs"});
    check(!e.ok(), "a missing vertex file also stays empty");
    check(count("[WARN]") == 1 && count("[ERROR]") == 0,
          "warned once, not errored");
    check(count("ghost.vs") == 1, "and it names the file that's actually gone");
  }

  // The shader that does exist still loads, so the early out isn't eating
  // real work.
  captured.clear();
  {
    auto blur = effects::Effect::load("blur");
    check(blur.ok(), "blur still loads");
    check(count("[WARN] effects:") == 0 && count("[ERROR] effects:") == 0,
          "quietly");
  }
  log_sink_fn = nullptr;
  printf("effect_missing_shader_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

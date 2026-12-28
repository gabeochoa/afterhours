// Shader loads must not fail silently. Raylib swaps in its default program
// when a program fails to link or a file goes missing, and that program has
// a perfectly good id, so the old `shader.id != 0` check called a broken
// shader loaded and an e2e run could pass while the game drew flat. These
// checks pin the three pieces that make the failure visible instead:
// is_shader_valid for the handle, a name on every load, and the per-run
// failure collector behind `expect_no_shader_failures`.
//
// Raylib runs the full path headless. Sokol has no fallback program at all,
// so its section checks that rejected sources still reach the collector.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "../src/graphics.h"
#ifdef AFTER_HOURS_USE_RAYLIB
#include "../src/backends/raylib/rlgl_include.h"
#endif
#include "../src/plugins/e2e_testing/shader_commands.h"
#include "../src/plugins/effects.h"
#ifdef AFTER_HOURS_USE_RAYLIB
#include "../src/plugins/house_of_cards.h"
#endif

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static const g::ShaderLoadFailure *find_failure(const std::string &name) {
  for (const auto &f : g::shader_failures())
    if (f.name == name)
      return &f;
  return nullptr;
}

static bool contains(const std::string &text, const char *needle) {
  return text.find(needle) != std::string::npos;
}

// Run one e2e command through the registered handlers, exactly as a script
// would, and hand back the command so the checks can read its verdict.
struct Verdict {
  bool consumed = false;
  bool ok = false;
  std::string error_message;
  bool is_consumed() const { return consumed; }
  bool succeeded() const { return ok; }
};

static Verdict run_command(const char *name, std::vector<std::string> args) {
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);
  SystemManager sm;
  testing::shader_commands::register_shader_commands(sm);
  auto &cmd = collection.createEntity().addComponent<testing::PendingE2ECommand>();
  cmd.name = name;
  cmd.args = std::move(args);
  collection.merge_entity_arrays();
  sm.tick(EntityHelper::get_entities_for_mod(), 0.f);
  const Verdict out{cmd.is_consumed(), cmd.succeeded(), cmd.error_message};
  EntityHelper::set_default_collection(nullptr);
  return out;
}

#ifdef AFTER_HOURS_USE_RAYLIB
static const char *kGoodFs = R"(#version 330
in vec2 fragTexCoord;
uniform float uX;
out vec4 finalColor;
void main() { finalColor = vec4(uX, fragTexCoord, 1.0); }
)";
// Compiles, then fails to link: the default vertex shader writes no `nope`.
// This is the case raylib covers up with its default program.
static const char *kLinkBadFs = R"(#version 330
in vec3 nope;
out vec4 finalColor;
void main() { finalColor = vec4(nope, 1.0); }
)";
static const char *kCompileBadFs = "#version 330\nthis is not glsl\n";

static void raylib_checks() {
  const unsigned int default_id = raylib::rlGetShaderIdDefault();
  check(default_id != 0, "headless GL has a default shader to fall back to");

  g::clear_shader_failures();
  auto good = g::load_shader_from_memory_named("good", nullptr, kGoodFs);
  check(g::is_shader_valid(good), "a compiling custom shader is valid");
  check(g::shader_failures().empty(), "a good load records nothing");
  check(g::get_shader_location(good, "uX") >= 0,
        "the good shader keeps its uniforms");
  g::unload_shader(good);
  check(good.id == 0 && !g::is_shader_valid(good),
        "unloading clears the handle instead of leaving a stale id");
  check(!g::is_shader_valid(g::ShaderType{}), "an empty handle isn't valid");

  auto broken =
      g::load_shader_from_memory_named("broken_compile", nullptr, kCompileBadFs);
  check(!g::is_shader_valid(broken), "a compile failure isn't valid");
  const auto *compile_failure = find_failure("broken_compile");
  check(compile_failure && contains(compile_failure->reason, "no shader"),
        "the collector names the compile failure");
  check(compile_failure && compile_failure->fragment == "<memory>" &&
            compile_failure->vertex.empty(),
        "a memory load records which stages came from memory");

  auto fallen_back =
      g::load_shader_from_memory_named("broken_link", nullptr, kLinkBadFs);
  check(fallen_back.id == default_id,
        "raylib still returns its default program, so release draws as before");
  check(fallen_back.id != 0 && !g::is_shader_valid(fallen_back),
        "the default program isn't a valid custom shader");
  const auto *link_failure = find_failure("broken_link");
  check(link_failure && contains(link_failure->reason, "fallback"),
        "the collector calls the link failure a fallback");
  g::unload_shader(fallen_back);

  // The assertion has to fail on what the collector already holds, and it
  // has to say which shader broke.
  const auto verdict = run_command("expect_no_shader_failures", {});
  check(verdict.is_consumed() && !verdict.succeeded(),
        "expect_no_shader_failures fails after a real fallback");
  check(contains(verdict.error_message, "broken_link") &&
            contains(verdict.error_message, "broken_compile"),
        "the e2e failure names every broken shader");
  check(run_command("expect_no_shader_failures", {"good"}).succeeded(),
        "expect_no_shader_failures <name> ignores other shaders");

  // An unnamed file load still has to be identifiable in the report.
  auto missing = g::load_shader(nullptr, "/nonexistent/nope.fs");
  check(missing.id == default_id && !g::is_shader_valid(missing),
        "a missing fragment file falls back to the default program");
  const auto *missing_failure = find_failure("/nonexistent/nope.fs");
  check(missing_failure && contains(missing_failure->reason, "not found"),
        "an unnamed load is recorded under its path, with the reason");
  g::unload_shader(missing);

  // The sneakiest case: one stage is missing and the other links happily
  // against raylib's default stage, so the handle itself looks custom.
  auto hybrid = g::load_shader_named("hybrid", "/nonexistent/nope.vs",
                                     "resources/shaders/blur.fs");
  check(g::is_shader_valid(hybrid),
        "a hybrid of default vertex and custom fragment is a live program");
  const auto *hybrid_failure = find_failure("hybrid");
  check(hybrid_failure && contains(hybrid_failure->reason, "nope.vs"),
        "the collector still records the missing stage");
  g::unload_shader(hybrid);

  const size_t before = g::shader_failures().size();
  auto plain_default = g::load_shader_from_memory(nullptr, nullptr);
  check(plain_default.id == default_id && !g::is_shader_valid(plain_default),
        "asking for no stages gives the default program");
  check(g::shader_failures().size() == before,
        "asking for the default on purpose isn't a failure");
  g::unload_shader(plain_default);

  // A game that retries a broken reload every frame shouldn't grow the
  // collector without bound.
  g::load_shader_from_memory_named("broken_compile", nullptr, kCompileBadFs);
  check(g::shader_failures().size() == before,
        "an identical failure doesn't add a second entry");
  check(find_failure("broken_compile") &&
            find_failure("broken_compile")->count == 2,
        "an identical failure counts its repeats instead");

  auto blur = g::load_shader_named("blur_file", nullptr,
                                   "resources/shaders/blur.fs");
  check(g::is_shader_valid(blur) && !find_failure("blur_file"),
        "the shipped blur shader loads clean by file");
  g::unload_shader(blur);

  g::clear_shader_failures();
  check(g::shader_failures().empty(), "clearing empties the collector");
  check(run_command("expect_no_shader_failures", {}).succeeded(),
        "expect_no_shader_failures passes on a clean run");

  // Effects own their names already, so they shouldn't need any new code
  // in a game to show up here.
  {
    auto e = effects::Effect::load_from_memory("effect_link",
                                                {"", kLinkBadFs});
    check(!e.ok(), "an effect that fell back doesn't report itself loaded");
    check(find_failure("effect_link") != nullptr,
          "the collector records the effect under its own name");
  }
  {
    auto e = effects::Effect::load_files(
        "effect_missing", effects::ShaderFiles{"", "/nonexistent/x.fs"});
    check(!e.ok(), "a missing effect file fails closed");
    check(find_failure("effect_missing") != nullptr,
          "a file the effects loader couldn't even read still gets recorded");
  }
  {
    auto e = effects::Effect::load_from_memory("effect_good", {"", kGoodFs});
    effects::Effect moved = std::move(e);
    check(moved.ok(), "a moved effect keeps its shader");
    check(e.shader.id == 0,
          "the moved-from effect can't unload the shader it gave away");
  }

  // The library's own shaders go through the same door. A bad lighting
  // snippet used to crash house_of_cards outright, because raylib returns
  // a null location table with a compile failure.
  g::clear_shader_failures();
  auto lit = load_lit_shader();
  check(g::is_shader_valid(lit) && g::shader_failures().empty(),
        "the default lit shader loads clean");
  g::unload_shader(lit);
  auto bad_lit = load_lit_shader("this is not glsl");
  check(!g::is_shader_valid(bad_lit), "a bad lighting snippet isn't valid");
  check(find_failure("afterhours.lit_shader") != nullptr,
        "the collector records the lit shader failure");
  auto bad_cards = house_of_cards::load_shader("this is not glsl");
  check(!g::is_shader_valid(bad_cards),
        "a bad card lighting snippet fails instead of crashing");
  check(find_failure("afterhours.house_of_cards") != nullptr,
        "the collector records the card shader failure");
  g::clear_shader_failures();
  auto cards = house_of_cards::load_shader();
  check(g::is_shader_valid(cards) && g::shader_failures().empty(),
        "the unlit card shader loads clean");
  g::unload_shader(cards);
}
#else
static void sokol_checks() {
  g::clear_shader_failures();
  auto blur = g::load_shader_named("blur_file", nullptr,
                                   "resources/shaders/blur.fs");
  check(g::is_shader_valid(blur) && g::shader_failures().empty(),
        "the builtin blur loads clean by file");
  const auto blur_copy = blur;
  g::unload_shader(blur);
  check(!g::is_shader_valid(blur) && !g::is_shader_valid(blur_copy),
        "an unloaded sokol shader isn't valid through a stale copy");
  check(!g::is_shader_valid(g::ShaderType{9999}),
        "an invented sokol id isn't valid");

  auto mem = g::load_shader_from_memory_named("mem_glsl", nullptr,
                                              "#version 330\nvoid main(){}");
  check(!g::is_shader_valid(mem), "sokol rejects GLSL from memory");
  const auto *mem_failure = find_failure("mem_glsl");
  check(mem_failure && contains(mem_failure->reason, "no shader"),
        "the collector records the rejected memory shader");

  const auto unknown =
      std::filesystem::temp_directory_path() / "ah_unknown_shader.fs";
  std::ofstream(unknown) << "#version 330\nvoid main() {}\n";
  auto rejected = g::load_shader_named("unknown", nullptr,
                                       unknown.string().c_str());
  check(!g::is_shader_valid(rejected) && find_failure("unknown") != nullptr,
        "a file with no Metal implementation reaches the collector");
  std::filesystem::remove(unknown);

  auto missing = g::load_shader(nullptr, "/nonexistent/nope.fs");
  check(!g::is_shader_valid(missing), "a missing file isn't valid on sokol");
  const auto *missing_failure = find_failure("/nonexistent/nope.fs");
  check(missing_failure && contains(missing_failure->reason, "not found"),
        "an unnamed load is recorded under its path, with the reason");

  // Sokol has no default program to hand back, so this one is a failure
  // here even though raylib can honour it.
  auto nothing = g::load_shader_named("nothing", nullptr, nullptr);
  check(!g::is_shader_valid(nothing) && find_failure("nothing") != nullptr,
        "asking sokol for no stages at all is recorded");

  const auto verdict = run_command("expect_no_shader_failures", {});
  check(!verdict.succeeded() && contains(verdict.error_message, "mem_glsl"),
        "expect_no_shader_failures fails and names the shader");

  g::clear_shader_failures();
  auto e = effects::Effect::load_from_memory("effect_mem",
                                              {"", "#version 330\n"});
  check(!e.ok() && find_failure("effect_mem") != nullptr,
        "an effect sokol rejects is recorded under its own name");
  g::clear_shader_failures();
  check(run_command("expect_no_shader_failures", {}).succeeded(),
        "expect_no_shader_failures passes on a clean run");
}
#endif

int main() {
#ifdef AFTER_HOURS_USE_RAYLIB
  // The broken shaders below are the point, and raylib is chatty about them.
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
#endif
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  cfg.title = "shader fallback test";
  files::init("shader_fallback_test");
  if (!g::init(cfg)) {
    std::printf("FAIL: headless graphics init failed\n");
    return 1;
  }
  files::init("shader_fallback_test");
#ifdef AFTER_HOURS_USE_RAYLIB
  raylib_checks();
#else
  sokol_checks();
#endif
  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

// `expect_no_shader_failures` has to work in a game that only calls
// register_builtin_handlers, because the whole point is adding one line to
// a script rather than wiring up a subsystem first. No GPU here: the
// collector gets its entries through record_shader_failure, which is also
// the door a game with its own loader would use. shader_fallback_test
// covers the same command against shaders that really broke.

#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) && \
    !defined(AFTER_HOURS_USE_NONE)
#define AFTER_HOURS_USE_NONE 1
#endif

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <afterhours/src/plugins/e2e_testing/e2e_testing.h>

using namespace afterhours;
using namespace afterhours::testing;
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

struct Fixture {
  EntityCollection collection;
  SystemManager systems;

  Fixture() {
    EntityHelper::set_default_collection(&collection);
    register_builtin_handlers(systems);
  }
  ~Fixture() { EntityHelper::set_default_collection(nullptr); }

  PendingE2ECommand &run(const std::string &name,
                         std::vector<std::string> args = {}) {
    auto &cmd = collection.createEntity().addComponent<PendingE2ECommand>();
    cmd.name = name;
    cmd.args = std::move(args);
    collection.merge_entity_arrays();
    systems.tick(EntityHelper::get_entities_for_mod(), 0.f);
    return cmd;
  }
};

static bool contains(const std::string &text, const char *needle) {
  return text.find(needle) != std::string::npos;
}

int main() {
  Fixture f;
  g::clear_shader_failures();

  check(f.run("expect_no_shader_failures").succeeded(),
        "a clean run passes through the builtin handlers");
  PendingE2ECommand &never = f.run("expect_no_shader_failures", {"water"});
  check(!never.succeeded() && contains(never.error_message, "never loaded"),
        "a named check can't pass for a shader nobody loaded");

  g::record_shader_failure("water", "", "<memory>",
                           "backend returned a fallback shader");
  g::record_shader_failure("sky", "sky.vs", "sky.fs", "file not found");
  g::record_shader_failure("sky", "sky.vs", "sky.fs", "file not found");
  g::record_shader_load_attempt("terrain");
  check(g::shader_failures().size() == 2,
        "repeats fold into one entry per distinct failure");
  check(g::shader_failures()[1].count == 2, "and the repeat still counts");

  PendingE2ECommand &all = f.run("expect_no_shader_failures");
  check(all.is_consumed() && !all.succeeded(),
        "a recorded fallback fails the script at once");
  check(!all.is_retry(),
        "it doesn't retry, since a failure can't un-happen on a later frame");
  check(contains(all.error_message, "water") &&
            contains(all.error_message, "sky") &&
            contains(all.error_message, "sky.fs") &&
            contains(all.error_message, "x2"),
        "the message names each shader, its files and its repeats");

  PendingE2ECommand &one = f.run("expect_no_shader_failures", {"water"});
  check(!one.succeeded() && contains(one.error_message, "water") &&
            !contains(one.error_message, "sky"),
        "a named check reports only the shader it was asked about");
  check(f.run("expect_no_shader_failures", {"terrain"}).succeeded(),
        "a named check passes for a shader that loaded");

  PendingE2ECommand &bad =
      f.run("expect_no_shader_failures", {"water", "extra"});
  check(!bad.succeeded() && contains(bad.error_message, "requires"),
        "extra arguments fail with the usage instead of being ignored");

  check(f.run("clear_shader_failures").succeeded(),
        "a script can start a fresh window");
  check(g::shader_failures().empty(), "clearing really empties the collector");
  check(f.run("expect_no_shader_failures").succeeded(),
        "the assertion passes again after the clear");
  check(f.run("expect_no_shader_failures", {"terrain"}).succeeded(),
        "a shader loaded before the clear still counts as attempted");
  PendingE2ECommand &bad_clear = f.run("clear_shader_failures", {"water"});
  check(!bad_clear.succeeded() && contains(bad_clear.error_message, "no arguments"),
        "clear_shader_failures takes no arguments");

  // The lines a person actually writes have to survive the script parser.
  const auto script =
      std::filesystem::temp_directory_path() / "ah_shader_commands.e2e";
  std::ofstream(script) << "expect_no_shader_failures\n"
                           "expect_no_shader_failures water\n"
                           "clear_shader_failures\n";
  const auto parsed = parse_script(script.string());
  std::filesystem::remove(script);
  check(parsed.size() == 3 && parsed[0].args.empty() &&
            parsed[1].args == std::vector<std::string>{"water"} &&
            parsed[2].name == "clear_shader_failures" &&
            parsed[0].parse_error.empty(),
        "the script parser takes all three spellings as written");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

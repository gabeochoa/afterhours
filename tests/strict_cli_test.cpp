#include <afterhours/src/plugins/e2e_testing/strict_cli.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours::testing;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static CLIFlags game_flags() {
  CLIFlags flags("toss", "A game about throwing things.");
  flags.bool_flag("--test", "Run the game's tests", false, "-t")
      .bool_flag("--sound", "Enable sound", true)
      .int_flag("--seed", "RNG seed", 7)
      .float_flag("--gravity", "Gravity", 9.8f)
      .string_flag("--username", "Player name", "gabe");
  return flags;
}

template <typename F>
static auto with_argv(std::vector<std::string> words, F &&f) {
  std::vector<char *> argv{const_cast<char *>("app")};
  for (auto &w : words)
    argv.push_back(w.data());
  return f(static_cast<int>(argv.size()), argv.data());
}

static CLIResult parse(std::vector<std::string> words) {
  return with_argv(std::move(words), [](int argc, char *argv[]) {
    return game_flags().parse(argc, argv);
  });
}

int main() {
  // The close criterion, derived from the parser's own table rather than a
  // hand-copied list: a flag added to E2E_FLAG_SPECS is exercised here on
  // the day it's added, in both spellings, through both parsers.
  check(!E2E_FLAG_SPECS.empty(), "the flag table isn't empty");
  for (const auto &spec : E2E_FLAG_SPECS) {
    const std::string name(spec.name);
    for (const bool joined : {false, true}) {
      if (joined && !spec.takes_value())
        continue;
      std::vector<std::string> words;
      if (!spec.takes_value())
        words = {name};
      else if (joined)
        words = {name + "=1"};
      else
        words = {name, "1"};
      const E2EArgs direct =
          with_argv(words, [](int c, char *v[]) { return parse_e2e_args(c, v); });
      const CLIResult strict = parse(words);
      check(direct.error.empty() && direct.consumed_flags.count(name),
            name + " is in the consumed set parse_e2e_args publishes");
      check(strict.ok() && strict.e2e.consumed_flags.count(name),
            name + (joined ? "=1" : "") +
                " can't break a strict game: " + strict.error);
      check(strict.help_text.find(name) != std::string::npos,
            name + " shows up in --help");
    }
  }
  // The four pharmasea's hand-copied allowlist fell behind on.
  for (const char *name : {"--update-baselines", "--timeout",
                           "--screenshot-dir", "--test-script-dir"})
    check(find_e2e_flag(name) != nullptr,
          std::string(name) + " is a library flag");
  check(parse({"--results-json=out.json"}).e2e.results_json == "out.json",
        "--results-json=<path> works, which it didn't before the table");

  {
    const auto r = parse({"--seed=42", "--gravity", "3.5", "--username",
                          "ada", "-t", "--sound=false", "--headless",
                          "--test-script", "a.e2e", "level1"});
    check(r.ok() && r.get_int("--seed") == 42 && r.get_float("--gravity") == 3.5f &&
              r.get_string("--username") == "ada" && r.get_bool("--test") &&
              !r.get_bool("--sound") && r.e2e.headless &&
              r.e2e.script_path == "a.e2e" &&
              r.positionals == std::vector<std::string>{"level1"},
          "typed game flags, alias, --seed=N, library flags, positional");
    check(r.was_set("--seed") && r.was_set("-t") && r.get_bool("-t"),
          "was_set and getters accept the alias");
  }
  {
    const auto r = parse({});
    check(r.ok() && r.get_int("--seed") == 7 && r.get_string("--username") == "gabe" &&
              r.get_bool("--sound") && !r.was_set("--seed"),
          "defaults hold and weren't set");
    check(parse({"--seed", "-5"}).get_int("--seed") == -5 &&
              parse({"--seed=-5"}).get_int("--seed") == -5,
          "negative numbers parse in both spellings");
    check(parse({"--seed", "1", "--seed", "2"}).get_int("--seed") == 2,
          "the last spelling wins");
    check(parse({"--username="}).get_string("--username").empty(),
          "an explicitly empty string is a value");
  }
  {
    const auto r = parse({"--username", "--headless"});
    check(r.ok() && r.get_string("--username") == "--headless" &&
              !r.e2e.headless,
          "a game flag's value isn't claimed again as a library flag");
    const auto other = parse({"--test-script", "--seed"});
    check(other.ok() && other.e2e.script_path == "--seed" &&
              other.get_int("--seed") == 7,
          "and a library flag's value isn't claimed again either");
    const auto after = parse({"--", "--seed", "--headless"});
    check(after.ok() && after.get_int("--seed") == 7 && !after.e2e.headless &&
              after.positionals.size() == 2,
          "-- ends flag parsing for both sets");
    check(!with_argv({"--", "--e2e"},
                     [](int c, char *v[]) { return should_run_e2e(c, v); }),
          "should_run_e2e stops at -- too");
  }

  {
    const auto r = parse({"--sed", "42"});
    check(!r.ok() && r.error.find("unknown flag '--sed'") != std::string::npos &&
              r.error.find("--help") != std::string::npos,
          "an unknown flag names itself: " + r.error);
    check(!parse({"--seedx=1"}).ok(), "near misses aren't prefix-matched");
    check(!parse({"-x"}).ok(), "unknown short flags are rejected too");
  }
  for (const auto &words : std::vector<std::vector<std::string>>{
           {"--seed"},
           {"--seed", "42abc"},
           {"--seed", "4.2"},
           {"--seed", "99999999999999999999"},
           {"--gravity", "nan"},
           {"--gravity", "heavy"},
           {"--sound=maybe"},
           {"--timeout"},
           {"--timeout", "soon"},
           {"--timeout=12abc"},
           {"--capture-scale", "2.5"},
           {"--help=please"}}) {
    const auto r = parse(words);
    check(!r.ok() && r.error.find(words[0].substr(0, words[0].find('='))) !=
                         std::string::npos,
          "bad value fails naming its flag: " + words[0] + " -> " + r.error);
  }

  {
    const auto r = parse({"--help"});
    check(r.ok() && r.help_requested &&
              r.help_text.find("--seed <int>") != std::string::npos &&
              r.help_text.find("-t, --test") != std::string::npos &&
              r.help_text.find("(default: 7)") != std::string::npos &&
              r.help_text.find("--test-script <path>") != std::string::npos,
          "--help lists game flags with aliases and defaults, plus library "
          "flags");
  }
  {
    CLIFlags clash("x");
    clash.int_flag("--timeout", "mine now");
    check(clash.parse(1, nullptr).error.find("--timeout") != std::string::npos,
          "declaring a library flag is a loud declaration error");
    CLIFlags twice("x");
    twice.int_flag("--seed", "a").int_flag("--seed", "b");
    check(!twice.parse(1, nullptr).ok(), "declaring a flag twice fails");
    bool threw = false;
    try {
      (void)parse({}).get_int("--username");
    } catch (const std::logic_error &) {
      threw = true;
    }
    check(threw, "reading a flag as the wrong type throws");
    threw = false;
    try {
      (void)parse({}).get_int("--never-declared");
    } catch (const std::logic_error &) {
      threw = true;
    }
    check(threw, "reading an undeclared flag throws");
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

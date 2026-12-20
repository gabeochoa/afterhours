#pragma once

#include "../../plugin.h"
#include "test_input.h"

#include <coroutine>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afterhours::testing {

enum class InputPacing { OnePerFrame, Immediate };

struct TestApp;

namespace test_app_detail {

struct Wait {
  enum class Kind { None, Frames, Condition } kind = Kind::None;
  int target_frame = 0;
  int start_frame = 0;
  int max_frames = 0;
  std::function<bool()> condition;
  bool timed_out = false;
};

struct TestPromise {
  // Not an aggregate: otherwise a helper's first string argument would
  // initialize error, and every type_text() would fail with its own text.
  TestPromise() = default;
  std::string error;
  bool done = false;
  const int *frame = nullptr;
  InputPacing pacing = InputPacing::OnePerFrame;
  Wait wait;
  std::unique_ptr<TestApp> child;

  TestApp get_return_object();
  std::suspend_always initial_suspend() noexcept { return {}; }
  std::suspend_always final_suspend() noexcept { return {}; }
  void unhandled_exception() {
    try {
      std::rethrow_exception(std::current_exception());
    } catch (const std::exception &e) {
      error = e.what();
    } catch (...) {
      error = "test threw an unknown exception";
    }
    done = true;
  }
  void return_void() { done = true; }
};

inline int current_frame_of(const TestPromise &promise) {
  if (!promise.frame)
    throw std::logic_error(
        "a TestApp only runs when a CoroutineTestRunner drives it");
  return *promise.frame;
}

} // namespace test_app_detail

struct TestApp {
  using promise_type = test_app_detail::TestPromise;

  std::coroutine_handle<promise_type> handle;
  std::coroutine_handle<promise_type> parent;

  explicit TestApp(std::coroutine_handle<promise_type> h) : handle(h) {}
  TestApp(const TestApp &) = delete;
  TestApp &operator=(const TestApp &) = delete;
  TestApp(TestApp &&other) noexcept
      : handle(std::exchange(other.handle, {})),
        parent(std::exchange(other.parent, {})) {}
  TestApp &operator=(TestApp &&other) noexcept {
    if (this != &other) {
      if (handle)
        handle.destroy();
      handle = std::exchange(other.handle, {});
      parent = std::exchange(other.parent, {});
    }
    return *this;
  }
  ~TestApp() {
    if (handle)
      handle.destroy();
  }

  bool is_done() const { return !handle || handle.promise().done; }
  std::string error() const {
    return handle ? handle.promise().error : std::string{};
  }

  // A TestApp is its own awaitable, so a helper such as type_text() or a
  // game's launch_game() composes with co_await instead of becoming a second
  // mechanism the runner has to know about.
  bool await_ready() const { return !handle; }
  void await_suspend(std::coroutine_handle<promise_type> parent_handle) {
    auto &parent_promise = parent_handle.promise();
    test_app_detail::current_frame_of(parent_promise);
    handle.promise().frame = parent_promise.frame;
    handle.promise().pacing = parent_promise.pacing;
    parent_promise.child = std::make_unique<TestApp>(std::move(*this));
    parent = parent_handle;
  }
  void await_resume() {
    if (!parent)
      throw std::logic_error("cannot co_await a moved-from TestApp");
    auto child = std::move(parent.promise().child);
    if (child && !child->error().empty())
      throw std::runtime_error(child->error());
  }
};

inline TestApp test_app_detail::TestPromise::get_return_object() {
  return TestApp{std::coroutine_handle<TestPromise>::from_promise(*this)};
}

namespace test_app_detail {

struct WaitFrames {
  int frames;
  bool await_ready() const { return frames <= 0; }
  void await_suspend(std::coroutine_handle<TestPromise> h) const {
    auto &promise = h.promise();
    promise.wait = {.kind = Wait::Kind::Frames,
                    .target_frame = current_frame_of(promise) + frames};
  }
  void await_resume() const {}
};

struct WaitCondition {
  std::function<bool()> condition;
  int max_frames;
  std::string what;
  std::coroutine_handle<TestPromise> handle;

  bool await_ready() const { return condition && condition(); }
  void await_suspend(std::coroutine_handle<TestPromise> h) {
    handle = h;
    auto &promise = h.promise();
    promise.wait = {.kind = Wait::Kind::Condition,
                    .start_frame = current_frame_of(promise),
                    .max_frames = max_frames,
                    .condition = condition};
  }
  void await_resume() {
    if (!handle)
      return;
    const bool timed_out = handle.promise().wait.timed_out;
    handle.promise().wait = {};
    if (!timed_out)
      return;
    throw std::runtime_error(std::format(
        "{} not met within {} frames (frame {})",
        what.empty() ? "condition" : what, max_frames,
        current_frame_of(handle.promise())));
  }
};

template <typename T> struct ReadPromise {
  T (*read)(const TestPromise &);
  std::optional<T> value;
  bool await_ready() const { return false; }
  bool await_suspend(std::coroutine_handle<TestPromise> h) {
    value = read(h.promise());
    return false;
  }
  T await_resume() { return *value; }
};

} // namespace test_app_detail

inline auto wait_for_frames(int frames) {
  return test_app_detail::WaitFrames{frames};
}

inline auto wait_for_condition(std::function<bool()> condition,
                               int max_frames = 300, std::string what = {}) {
  return test_app_detail::WaitCondition{std::move(condition), max_frames,
                                        std::move(what), {}};
}

inline auto test_frame() {
  return test_app_detail::ReadPromise<int>{
      [](const test_app_detail::TestPromise &p) {
        return test_app_detail::current_frame_of(p);
      },
      std::nullopt};
}

inline auto test_pacing() {
  return test_app_detail::ReadPromise<InputPacing>{
      [](const test_app_detail::TestPromise &p) { return p.pacing; },
      std::nullopt};
}

// The injector shows a press one frame after it was injected. This resumes
// after the game has had that frame, so the next line may assert.
inline TestApp press_key(int key) {
  test_input::push_key(key);
  co_await wait_for_frames(2);
}

inline TestApp press_keys(std::vector<int> keys) {
  const auto pacing = co_await test_pacing();
  if (pacing == InputPacing::Immediate) {
    for (int key : keys)
      test_input::push_key(key);
    co_await wait_for_frames(2);
    co_return;
  }
  for (int key : keys)
    co_await press_key(key);
}

inline TestApp type_text(std::string text) {
  const auto codepoints = test_input::decode_text(text);
  if (!codepoints)
    throw std::runtime_error(
        std::format("type_text: '{}' is not valid UTF-8", text));
  const auto pacing = co_await test_pacing();
  if (pacing == InputPacing::Immediate) {
    for (int cp : *codepoints)
      test_input::push_char(cp);
    co_await wait_for_frames(1);
    co_return;
  }
  for (int cp : *codepoints) {
    test_input::push_char(cp);
    co_await wait_for_frames(1);
  }
}

inline TestApp click(float x, float y) {
  test_input::simulate_click(x, y);
  co_await wait_for_frames(2);
}

inline void fail_test(std::string_view what,
                      std::source_location where =
                          std::source_location::current()) {
  throw std::runtime_error(std::format("{} ({}:{})", what, where.file_name(),
                                       where.line()));
}

inline void expect(bool ok, std::string_view what,
                   std::source_location where =
                       std::source_location::current()) {
  if (!ok)
    fail_test(what, where);
}

template <typename Actual, typename Expected>
void expect_eq(const Actual &actual, const Expected &expected,
               std::string_view what,
               std::source_location where =
                   std::source_location::current()) {
  if (actual == expected)
    return;
  if constexpr (requires { std::format("{}", actual); } &&
                requires { std::format("{}", expected); }) {
    fail_test(std::format("{}: expected {}, got {}", what, expected, actual),
              where);
  } else {
    fail_test(std::format("{}: values differ", what), where);
  }
}

inline std::map<std::string, std::function<TestApp()>> &test_registry() {
  static std::map<std::string, std::function<TestApp()>> tests;
  return tests;
}

namespace test_app_detail {
struct TestRegistrar {
  TestRegistrar(std::string name, std::function<TestApp()> make) {
    if (!test_registry().emplace(name, std::move(make)).second) {
      std::fprintf(stderr, "duplicate TEST(%s)\n", name.c_str());
      std::abort();
    }
  }
};
} // namespace test_app_detail

inline std::string test_list_text() {
  std::string out = "Available tests:\n";
  for (const auto &[name, make] : test_registry()) {
    (void)make;
    out += std::format("  - {}\n", name);
  }
  return out;
}

struct CoroutineTestRunner {
  int frame_budget = 6000;
  InputPacing pacing = InputPacing::OnePerFrame;
  int frame = 0;
  std::string test_name;
  bool complete = false;
  std::string error;

  CoroutineTestRunner() = default;
  CoroutineTestRunner(const CoroutineTestRunner &) = delete;
  CoroutineTestRunner &operator=(const CoroutineTestRunner &) = delete;

  bool start(std::string name, TestApp test) {
    test_name = std::move(name);
    frame = 0;
    complete = false;
    error.clear();
    test_input::reset_all();
    if (!test.handle) {
      complete = true;
      error = std::format("test '{}' is a moved-from TestApp", test_name);
      return false;
    }
    test_input::detail::test_mode = true;
    test.handle.promise().frame = &frame;
    test.handle.promise().pacing = pacing;
    current = std::move(test);
    return true;
  }

  bool start(std::string_view name) {
    const auto it = test_registry().find(std::string(name));
    if (it == test_registry().end()) {
      test_name = std::string(name);
      complete = true;
      error = std::format("test '{}' not found\n{}", name, test_list_text());
      return false;
    }
    return start(it->first, it->second());
  }

  bool running() const { return current.has_value() && !complete; }
  bool passed() const { return complete && error.empty(); }

  // Owns test_input::reset_frame(): don't also tick the e2e script app, or a
  // press matures and expires in the same frame.
  void tick() {
    if (!running())
      return;
    if (frame >= frame_budget) {
      finish(std::format(
          "test '{}' timed out: frame budget of {} frames ran out at frame {}",
          test_name, frame_budget, frame));
      return;
    }
    test_input::reset_frame();
    ++frame;
    drive();
  }

private:
  std::optional<TestApp> current;

  void finish(std::string message) {
    error = std::move(message);
    complete = true;
    current.reset();
    test_input::reset_all();
    test_input::detail::test_mode = false;
  }

  static bool wait_ready(test_app_detail::TestPromise &promise, int frame) {
    using Kind = test_app_detail::Wait::Kind;
    auto &wait = promise.wait;
    if (wait.kind == Kind::None)
      return true;
    if (wait.kind == Kind::Frames) {
      if (frame < wait.target_frame)
        return false;
      wait = {};
      return true;
    }
    const bool met = wait.condition && wait.condition();
    const bool timed_out = frame - wait.start_frame >= wait.max_frames;
    if (!met && !timed_out)
      return false;
    wait.timed_out = timed_out && !met;
    wait.kind = Kind::None;
    wait.condition = {};
    return true;
  }

  void drive() {
    try {
      drive_inner();
    } catch (const std::exception &e) {
      error = e.what();
      finish(e.what());
    }
  }

  void drive_inner() {
    while (current && !current->is_done()) {
      TestApp *active = &*current;
      while (active->handle.promise().child &&
             !active->handle.promise().child->is_done())
        active = active->handle.promise().child.get();
      const bool child_finished = active->handle.promise().child != nullptr;
      if (!child_finished && !wait_ready(active->handle.promise(), frame))
        return;
      active->handle.resume();
    }
    if (current && current->is_done())
      finish(current->error());
  }
};

struct CoroutineTestState : BaseComponent {
  CoroutineTestRunner runner;
};

struct CoroutineTestsPlugin {
  std::string run_test;
  int frame_budget = 6000;
  InputPacing pacing = InputPacing::OnePerFrame;

  void install(PluginContext &ctx) const {
    auto &state = ctx.ensure_singleton<CoroutineTestState>();
    state.runner.frame_budget = frame_budget;
    state.runner.pacing = pacing;
    if (!run_test.empty())
      state.runner.start(run_test);
    ctx.add_system(Stage::PreUpdate,
                   [&state](float) { state.runner.tick(); });
  }
};
static_assert(InstallablePlugin<CoroutineTestsPlugin>);

struct TestAppArgs {
  bool list_tests = false;
  std::string run_test;
  int frame_budget = 6000;
  std::set<std::string> consumed_flags;
  std::string error;
};

inline TestAppArgs parse_test_app_args(int argc, char *argv[]) {
  TestAppArgs args;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--")
      break;
    const auto eq = arg.find('=');
    const std::string key =
        eq == std::string::npos ? arg : arg.substr(0, eq);
    const auto value = [&]() -> std::optional<std::string> {
      if (eq != std::string::npos)
        return arg.substr(eq + 1);
      if (i + 1 < argc)
        return std::string(argv[++i]);
      return std::nullopt;
    };
    if (key == "--list-tests") {
      args.list_tests = true;
    } else if (key == "--run-test" || key == "--test-frame-budget") {
      const auto v = value();
      if (!v || v->empty()) {
        args.error = std::format("{} requires a value", key);
        return args;
      }
      if (key == "--run-test") {
        args.run_test = *v;
      } else {
        size_t used = 0;
        try {
          args.frame_budget = std::stoi(*v, &used);
        } catch (...) {
          used = 0;
        }
        if (used != v->size() || args.frame_budget <= 0) {
          args.error = std::format(
              "--test-frame-budget: '{}' is not a positive frame count", *v);
          return args;
        }
      }
    } else {
      continue;
    }
    args.consumed_flags.insert(key);
  }
  return args;
}

} // namespace afterhours::testing

#ifndef AFTERHOURS_TEST_APP_NO_TEST_MACRO
#define TEST(name)                                                             \
  static ::afterhours::testing::TestApp test_##name();                         \
  static ::afterhours::testing::test_app_detail::TestRegistrar                 \
      test_registrar_##name{#name, test_##name};                               \
  static ::afterhours::testing::TestApp test_##name()
#endif

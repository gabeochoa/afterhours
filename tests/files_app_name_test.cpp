#include <afterhours/src/plugins/files.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

using afterhours::files;
namespace fs = std::filesystem;

static_assert(!std::is_default_constructible_v<files::ProvidesResourcePaths>);

static int failures = 0;
static void check(bool ok, const char *what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}

static void expect_abort(const std::function<void()> &call, const char *what) {
  std::fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    call();
    _exit(0);
  }
  int status = 0;
  check(pid > 0 && waitpid(pid, &status, 0) == pid, what);
  check(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT, what);
}

int main() {
  const fs::path home = fs::temp_directory_path() /
                        ("afh-app-name-" + std::to_string(::getpid()));
  fs::create_directories(home);
  setenv("HOME", home.c_str(), 1);

  expect_abort([] { files::init(""); }, "init with an empty name aborts");
  expect_abort([] { files::init("  \t"); }, "init with a blank name aborts");
  expect_abort([] { files::init(".."); }, "init with .. aborts");
  expect_abort(
      [] {
        afterhours::SystemManager systems;
        afterhours::PluginContext(systems).use(afterhours::FilesPlugin{});
      },
      "FilesPlugin without a name aborts");
  expect_abort(
      [] {
        files::add_singleton_components(
            afterhours::EntityHelper::createPermanentEntity());
      },
      "the PluginCore default aborts");
  check(files::get_provider() == nullptr, "a refused name installs nothing");

  {
    files::TestRoots roots;
    files::init("app_name_test");
    check(files::get_save_path() == roots.save, "a named game still initializes");
  }
  std::error_code ec;
  fs::remove_all(home, ec);
  if (failures == 0)
    std::printf("files_app_name_test: all checks passed\n");
  return failures ? 1 : 0;
}

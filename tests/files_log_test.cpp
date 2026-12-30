// The logger fills in {}, so a %s would print as itself and lose the path.
#include <afterhours/src/plugins/files.h>

#include "check.h"

#include <filesystem>
#include <string>

static std::string logged;

int main() {
  const afterhours::files::TestRoots roots;
  afterhours::files::init("files_log_test", "resources");
  log_sink_fn = [](const char *, const char *message) { logged += message; };

  const auto made = roots.root / "made_here";
  afterhours::files::ensure_directory_exists(made);
  check(logged.find(made.string()) != std::string::npos,
        "creating a directory logs its path");
  check(logged.find('%') == std::string::npos, "no placeholder is left over");
  return report();
}

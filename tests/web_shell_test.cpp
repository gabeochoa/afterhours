// Runs tests/web_sim/shell_dom_probe.mjs, which executes the real inline
// script from tools/web/shell.html under Node with a stub DOM. This file is
// only the harness that gets it into tests/Makefile.
//
// Node is on the macOS CI runner and on any machine with emsdk installed,
// but it isn't a dependency of the C++ library, so a machine without it
// skips loudly rather than failing the whole suite over a shell script.

#include <cstdio>
#include <cstdlib>
#include <string>

#ifndef AFTERHOURS_TEST_ROOT
#error "AFTERHOURS_TEST_ROOT must name the checkout (tests/Makefile sets it)"
#endif

int main() {
  if (std::system("command -v node >/dev/null 2>&1") != 0) {
    std::printf("SKIP: node isn't on PATH, so the shell.html probe didn't "
                "run\n");
    return 0;
  }
  const std::string root = AFTERHOURS_TEST_ROOT;
  const std::string cmd =
      "node '" + root + "/tests/web_sim/shell_dom_probe.mjs' '" + root + "'";
  const int status = std::system(cmd.c_str());
  if (status != 0) {
    std::fprintf(stderr, "shell_dom_probe.mjs failed (status %d)\n", status);
    return 1;
  }
  std::printf("web_shell_test PASS\n");
  return 0;
}

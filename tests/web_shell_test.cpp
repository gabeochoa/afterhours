// Node is not a C++ dependency, so absence skips loudly.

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

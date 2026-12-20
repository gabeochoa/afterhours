// Runs tests/compiled_input_check.py, which is where the test is: the
// same injected frame polled through the static library and header-only,
// on every backend arm, with the same answers required from both.

#include <cstdlib>
#include <string>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_input_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  std::string command = "python3 '";
  command += AFTERHOURS_REPO_ROOT;
  command += "/tests/compiled_input_check.py'";
#ifdef AFTERHOURS_TEST_CXX
  command += " --cxx '";
  command += AFTERHOURS_TEST_CXX;
  command += "'";
#endif
#ifdef AFTERHOURS_BREW_INCLUDE
  command += " --brew-include '";
  command += AFTERHOURS_BREW_INCLUDE;
  command += "'";
#endif
#ifdef AFTERHOURS_RAYLIB_PREFIX
  command += " --raylib-prefix '";
  command += AFTERHOURS_RAYLIB_PREFIX;
  command += "'";
#endif
  return std::system(command.c_str()) == 0 ? 0 : 1;
}

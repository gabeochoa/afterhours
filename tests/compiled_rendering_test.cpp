// Runs tests/compiled_rendering_check.py, which is where the test is:
// the same commands and widget scene through the static library and
// header-only, with the same recorded draws and pixels required.

#include <cstdlib>
#include <string>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_rendering_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  std::string command = "python3 '";
  command += AFTERHOURS_REPO_ROOT;
  command += "/tests/compiled_rendering_check.py'";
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

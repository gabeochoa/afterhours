// Runs tests/compiled_autolayout_check.py, which is where the test is: the
// same trees laid out through the static library and header-only, with the
// same rects required from both.

#include <cstdlib>
#include <string>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_autolayout_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  std::string command = "python3 '";
  command += AFTERHOURS_REPO_ROOT;
  command += "/tests/compiled_autolayout_check.py'";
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
  return std::system(command.c_str()) == 0 ? 0 : 1;
}

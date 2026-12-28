// Runs tests/compiled_ui_check.py, which is where the test is: the UI
// suites built through the Make glue against the static library and again
// header-only, with the same answers required from both.

#include <cstdlib>
#include <string>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_ui_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  std::string command = "python3 '";
  command += AFTERHOURS_REPO_ROOT;
  command += "/tests/compiled_ui_check.py'";
#ifdef AFTERHOURS_TEST_CXX
  command += " --cxx '";
  command += AFTERHOURS_TEST_CXX;
  command += "'";
#endif
#ifdef AFTERHOURS_TEST_INCLUDE
  command += " --include '";
  command += AFTERHOURS_TEST_INCLUDE;
  command += "'";
#endif
#ifdef AFTERHOURS_TEST_RAYLIB_PREFIX
  command += " --raylib-prefix '";
  command += AFTERHOURS_TEST_RAYLIB_PREFIX;
  command += "'";
#endif
  return std::system(command.c_str()) == 0 ? 0 : 1;
}

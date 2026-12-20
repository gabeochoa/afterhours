// Runs tests/compiled_backend_check.py, which is where the test is: one
// drawing game built through the Make glue and again header-only, on
// every backend this machine can run, with the same pixels required from
// both.

#include <cstdlib>
#include <string>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_backend_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  std::string command = "python3 '";
  command += AFTERHOURS_REPO_ROOT;
  command += "/tests/compiled_backend_check.py'";
#ifdef AFTERHOURS_TEST_CXX
  command += " --cxx '";
  command += AFTERHOURS_TEST_CXX;
  command += "'";
#endif
#ifdef AFTERHOURS_RAYLIB_INCLUDE
  command += " --raylib-include '";
  command += AFTERHOURS_RAYLIB_INCLUDE;
  command += "'";
#endif
#ifdef AFTERHOURS_RAYLIB_LIB
  command += " --raylib-lib '";
  command += AFTERHOURS_RAYLIB_LIB;
  command += "'";
#endif
#ifdef AFTERHOURS_BREW_INCLUDE
  command += " --brew-include '";
  command += AFTERHOURS_BREW_INCLUDE;
  command += "'";
#endif
  return std::system(command.c_str()) == 0 ? 0 : 1;
}

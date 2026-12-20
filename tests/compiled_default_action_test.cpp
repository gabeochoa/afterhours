// Runs tests/compiled_default_action_check.py, which is where the test
// is: the closed DefaultAction systems instantiated in the static
// library, the same apps header-only, and the symbols each unit defines.

#include <cstdlib>
#include <string>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_default_action_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  std::string command = "python3 '";
  command += AFTERHOURS_REPO_ROOT;
  command += "/tests/compiled_default_action_check.py'";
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
  return std::system(command.c_str()) == 0 ? 0 : 1;
}

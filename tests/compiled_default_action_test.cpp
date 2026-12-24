// Runs compiled_default_action_check.py.

#include <cstdlib>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_default_action_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  return std::system("python3 '" AFTERHOURS_REPO_ROOT
                     "/tests/compiled_default_action_check.py'"
#ifdef AFTERHOURS_TEST_CXX
                     " --cxx '" AFTERHOURS_TEST_CXX "'"
#endif
#ifdef AFTERHOURS_TEST_INCLUDE
                     " --include '" AFTERHOURS_TEST_INCLUDE "'"
#endif
                     ) == 0 ? 0 : 1;
}

// Runs compiled_component_config_check.py.

#include <cstdlib>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_component_config_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  return std::system("python3 '" AFTERHOURS_REPO_ROOT
                     "/tests/compiled_component_config_check.py'"
#ifdef AFTERHOURS_TEST_CXX
                     " --cxx '" AFTERHOURS_TEST_CXX "'"
#endif
#ifdef AFTERHOURS_BREW_INCLUDE
                     " --brew-include '" AFTERHOURS_BREW_INCLUDE "'"
#endif
                     ) == 0 ? 0 : 1;
}

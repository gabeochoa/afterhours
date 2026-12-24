// Runs compiled_backend_check.py.

#include <cstdlib>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_backend_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  return std::system("python3 '" AFTERHOURS_REPO_ROOT
                     "/tests/compiled_backend_check.py'"
#ifdef AFTERHOURS_TEST_CXX
                     " --cxx '" AFTERHOURS_TEST_CXX "'"
#endif
#ifdef AFTERHOURS_RAYLIB_INCLUDE
                     " --raylib-include '" AFTERHOURS_RAYLIB_INCLUDE "'"
#endif
#ifdef AFTERHOURS_RAYLIB_LIB
                     " --raylib-lib '" AFTERHOURS_RAYLIB_LIB "'"
#endif
#ifdef AFTERHOURS_BREW_INCLUDE
                     " --brew-include '" AFTERHOURS_BREW_INCLUDE "'"
#endif
                     ) == 0 ? 0 : 1;
}

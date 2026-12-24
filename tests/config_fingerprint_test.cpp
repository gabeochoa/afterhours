// Runs config_fingerprint_check.py (a binary can't assert it won't link).

#include <cstdlib>

#ifndef AFTERHOURS_REPO_ROOT
#error "config_fingerprint_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  return std::system("python3 '" AFTERHOURS_REPO_ROOT
                     "/tests/config_fingerprint_check.py'"
#ifdef AFTERHOURS_TEST_CXX
                     " --cxx '" AFTERHOURS_TEST_CXX "'"
#endif
#ifdef AFTERHOURS_RAYLIB_INCLUDE
                     " --raylib-include '" AFTERHOURS_RAYLIB_INCLUDE "'"
#endif
                     ) == 0 ? 0 : 1;
}

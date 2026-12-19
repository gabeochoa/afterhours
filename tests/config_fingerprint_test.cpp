// Runs tests/config_fingerprint_check.py, which is where the test is.
//
// The contract is that a mismatched archive does not link, and a binary
// cannot assert that about itself. The script compiles the units; this
// exists so the suite and CI run it with everything else instead of it
// being a file someone remembers to run.

#include <cstdlib>
#include <string>

#ifndef AFTERHOURS_REPO_ROOT
#error "config_fingerprint_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  std::string command = "python3 '";
  command += AFTERHOURS_REPO_ROOT;
  command += "/tests/config_fingerprint_check.py'";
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
  return std::system(command.c_str()) == 0 ? 0 : 1;
}

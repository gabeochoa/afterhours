// Runs tests/compiled_audio_image_check.py, which is where the test is:
// the same sound, image and capture work through the static library and
// header-only on none, psx, raylib and sokol, with the same pixels required
// from both and stb implemented exactly once per backend.

#include <cstdlib>
#include <string>

#ifndef AFTERHOURS_REPO_ROOT
#error "compiled_audio_image_test needs AFTERHOURS_REPO_ROOT (see tests/Makefile)"
#endif

int main() {
  std::string command = "python3 '";
  command += AFTERHOURS_REPO_ROOT;
  command += "/tests/compiled_audio_image_check.py'";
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

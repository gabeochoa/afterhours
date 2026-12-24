// The generated header must match the .glsl directory byte for byte.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include <afterhours/src/plugins/shaders_generated.h>

static int checks = 0, failures = 0;
static void check(bool ok, const std::string &what) {
  ++checks;
  if (!ok) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

int main() {
  namespace fs = std::filesystem;
  const fs::path dir = AFTERHOURS_SHADERS_DIR;
  check(fs::is_directory(dir), "the shader directory exists");

  std::set<std::string> on_disk;
  for (const auto &e : fs::directory_iterator(dir))
    if (e.path().extension() == ".glsl")
      on_disk.insert(e.path().filename().string());

  std::set<std::string> embedded;
  for (const auto &[name, text] : afterhours::shaders::SOURCES) {
    embedded.insert(std::string(name));
    std::ifstream in(dir / std::string(name), std::ios::binary);
    const std::string file((std::istreambuf_iterator<char>(in)),
                           std::istreambuf_iterator<char>());
    check(!file.empty(), std::string(name) + " isn't empty");
    check(file == text,
          std::string(name) +
              " matches the generated header (run tools/generate_shaders.py)");
  }
  check(on_disk == embedded,
        "every .glsl is embedded and nothing embedded has lost its file");
  std::printf("shader_files_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}

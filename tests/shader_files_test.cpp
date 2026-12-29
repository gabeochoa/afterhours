// shaders_generated.h has to be the .glsl files, byte for byte.
//
// The failure this guards isn't hypothetical in shape: edit a shader, forget
// tools/generate_shaders.py, and every game keeps compiling the old text
// while the file you reviewed says something else. So the test reads the
// directory itself rather than trusting the header's own list of what it
// embedded -- a new .glsl nobody regenerated for has to fail here too, and
// it wouldn't if the header got to name the files.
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
  // The two spliced shaders, named: a rename that updated the header but
  // not models.h would fail to compile there, not here, so this is only
  // about the parts a reader goes looking for by name.
  for (const char *want : {"default_lighting.glsl", "models_lit.fs_head.glsl",
                           "models_lit.fs_body.glsl",
                           "house_of_cards_card.fs_head.glsl",
                           "house_of_cards_card.fs_body.glsl"})
    check(on_disk.contains(want), std::string(want) + " is a file");

  std::printf("shader_files_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}

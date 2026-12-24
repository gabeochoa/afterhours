// The archive, without rebuilding the world in CI.
//
// The shared object the other C tests already built goes into
// libafterhours_c.a through the same ar step the recipe uses, and
// this binary links the archive rather than the object. A fresh clone
// running tools/c_api is the proof that belongs in the PR body,
// because it costs a full facade compile; this is the part worth
// paying for on every run.
#include "../src/afterhours_c.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

extern "C" int ah_c_build_scenario(int *out_checks);

int main() {
  int checks = 0, failures = 0;
  const auto check = [&](bool ok, const char *what) {
    checks++;
    if (!ok) {
      failures++;
      std::printf("  FAIL: %s\n", what);
    }
  };
  const std::filesystem::path archive = AH_C_ARCHIVE_PATH;
  std::ifstream in(archive, std::ios::binary);
  std::string magic(8, '\0');
  in.read(magic.data(), 8);
  check(magic == "!<arch>\n", "libafterhours_c.a is an archive");
  const auto size = std::filesystem::file_size(archive);
  std::printf("  archive %s, %zu bytes\n", archive.string().c_str(),
              static_cast<size_t>(size));
  check(size > 100000, "the archive holds a real object");

  // The recipe has to keep saying the things a consumer copies.
  std::filesystem::path root = ".";
  if (!std::filesystem::exists(root / "tools/c_api/Makefile"))
    root = "..";
  const auto read = [&](const char *path) {
    std::ifstream file(root / path);
    return std::string(std::istreambuf_iterator<char>(file),
                       std::istreambuf_iterator<char>());
  };
  const std::string makefile = read("tools/c_api/Makefile");
  check(makefile.find("libafterhours_c.a") != std::string::npos,
        "the recipe builds the archive");
  check(makefile.find("$(LIB) $(RAYLIB_LIB) $(PLATFORM_LIBS)") !=
            std::string::npos,
        "the recipe keeps the static link order");
  const std::string docs = read("docs/c_api.md");
  check(docs.find("5.5") != std::string::npos &&
            docs.find("top row first") != std::string::npos,
        "the docs carry the version table and capture contract");

  int c_checks = 0;
  failures += ah_c_build_scenario(&c_checks);
  checks += c_checks;
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}

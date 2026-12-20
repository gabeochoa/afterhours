// zig_sources_gate_test.cpp
// Runs the half of tools/test_zig_sources.py that doesn't need Zig, because
// CI doesn't have one. The half that builds real games is opt-in and says so;
// this one must not be mistaken for it, and it checks the count so a run
// that collected nothing can't pass.

#include <array>
#include <cstdio>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;

int main(int argc, char **argv) {
  (void)argc;
  std::error_code ec;
  const fs::path tools =
      fs::weakly_canonical(fs::path(argv[0]), ec).parent_path().parent_path() /
      "tools";
  if (!fs::exists(tools / "test_zig_sources.py")) {
    std::fprintf(stderr, "no test_zig_sources.py under %s\n",
                 tools.string().c_str());
    return 1;
  }
  const std::string command =
      "cd '" + tools.string() +
      "' && python3 -m unittest test_zig_sources.StaticTest 2>&1";
  FILE *pipe = popen(command.c_str(), "r");
  if (!pipe)
    return 1;
  std::string output;
  std::array<char, 4096> buffer{};
  while (std::fgets(buffer.data(), static_cast<int>(buffer.size()), pipe))
    output += buffer.data();
  const int status = pclose(pipe);
  std::fputs(output.c_str(), stdout);

  int ran = 0;
  const auto at = output.rfind("\nRan ");
  if (at != std::string::npos)
    ran = std::stoi(output.substr(at + 5));
  if (status != 0 || ran < 4) {
    std::fprintf(stderr, "test_zig_sources ran %d static tests, status %d\n",
                 ran, status);
    return 1;
  }
  std::printf("%d static zig source tests passed; the real zig build is "
              "opt-in, because CI has no zig\n",
              ran);
  return 0;
}

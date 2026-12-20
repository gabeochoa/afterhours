// web_smoke_gate_test.cpp
// Runs tools/test_web_smoke.py, because CI builds and runs these binaries and
// never calls a target that would find a Python test on its own. The count is
// checked too: a unittest run that collected nothing still exits zero.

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
  if (!fs::exists(tools / "test_web_smoke.py")) {
    std::fprintf(stderr, "no test_web_smoke.py under %s\n",
                 tools.string().c_str());
    return 1;
  }
  const std::string command = "cd '" + tools.string() +
                              "' && python3 -m unittest test_web_smoke 2>&1";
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
  if (status != 0 || ran < 10) {
    std::fprintf(stderr, "test_web_smoke ran %d tests, status %d\n", ran,
                 status);
    return 1;
  }
  std::printf("%d web smoke tests passed\n", ran);
  return 0;
}

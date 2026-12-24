// Windows crash stacks. On every other platform this is a skip, so the suite
// list stays one list; the windows-crash CI job is where it runs for real,
// crashing child copies of itself rather than calling the writer by hand.
#include <cstdio>

#ifndef _WIN32
int main() {
  std::printf("SKIP: crash_windows_test is Windows-only\n");
  return 0;
}
#else

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <afterhours/src/crash_handler.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  ++run;
  if (ok) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what);
}
static std::string read_all(const fs::path &p) {
  std::ifstream in(p);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

__declspec(noinline) static void crash_with_a_name_worth_finding(bool fault) {
  if (fault) {
    volatile int *bad = nullptr;
    *bad = 1;
  }
  std::abort();
}

int main(int argc, char **argv) {
  if (argc >= 3) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    afterhours::crash::install(argv[2]);
    afterhours::crash::set_running_system("WindowsPretendSystem");
    crash_with_a_name_worth_finding(std::string(argv[1]) == "fault");
    return 0;
  }
  const fs::path self = fs::absolute(argv[0]);
  for (const char *mode : {"abort", "fault"}) {
    const fs::path report =
        fs::temp_directory_path() / (std::string("afh-crash-") + mode + ".txt");
    std::error_code ec;
    fs::remove(report, ec);
    std::string command = "\"" + self.string() + "\" " + mode + " \"" +
                          report.string() + "\"";
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    DWORD status = 0;
    if (CreateProcessA(self.string().c_str(), command.data(), nullptr, nullptr,
                       FALSE, 0, nullptr, nullptr, &startup, &process)) {
      WaitForSingleObject(process.hProcess, 30000);
      GetExitCodeProcess(process.hProcess, &status);
      CloseHandle(process.hThread);
      CloseHandle(process.hProcess);
    }
    check(status != 0, "the child really crashed");
    const std::string text = read_all(report);
    std::printf("--- %s report ---\n%s\n", mode, text.c_str());
    check(text.find("WindowsPretendSystem") != std::string::npos,
          "the report names the running system");
    check(text.find("backtrace:") != std::string::npos &&
              text.find("#0") != std::string::npos,
          "frames were walked");
    check(text.find("stack trace unavailable") == std::string::npos &&
              text.find("@notimplemented") == std::string::npos,
          "Windows is not the unavailable platform any more");
    if (std::string(mode) == "fault")
      check(text.find("access violation") != std::string::npos,
            "a structured exception is named, not lost to signals");
    else
      check(text.find("SIGABRT") != std::string::npos, "abort is named");
    fs::remove(report, ec);
  }
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}
#endif

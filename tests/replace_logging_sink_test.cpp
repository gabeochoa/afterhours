// A host that replaced the logging macros, asking for the two things the
// library was keeping to itself: the log file and the crash tail.
//
// The logger below is the README's, with its console captured in a string
// so the test can tell the host's output apart from the library's. Its one
// forwarding line is the whole subject. Before src/log_sink.h there was
// nothing to write that line against, because the sink pointer lived in
// logging.h and a host logger has to exist before logging.h does.
#define AFTER_HOURS_REPLACE_LOGGING
#include <afterhours/src/log_sink.h>

#include <format>
#include <string>

inline std::string &host_console() {
  static std::string lines;
  return lines;
}

inline void my_log(const char *level, const std::string &text) {
  host_console() += std::string(level) + " " + text + "\n";
  afterhours::forward_to_log_sink(level, text.c_str());
}

#define log_trace(...) do {} while (0)
#define log_info(...) my_log("[INFO]", std::format(__VA_ARGS__))
#define log_warn(...) my_log("[WARN]", std::format(__VA_ARGS__))
#define log_error(...) my_log("[ERROR]", std::format(__VA_ARGS__))
#define log_once_per(duration, level, ...) do {} while (0)

#include <afterhours/ah.h>
#include <afterhours/src/crash_handler.h>
#include <afterhours/src/log_file.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static std::string read_all(const std::filesystem::path &path) {
  std::ifstream in(path);
  std::ostringstream contents;
  contents << in.rdbuf();
  return contents.str();
}

static bool has(const std::string &text, const char *needle) {
  return text.find(needle) != std::string::npos;
}

struct Score : BaseComponent {
  int points = 0;
};

int main() {
  const auto dir = std::filesystem::temp_directory_path();
  const auto log_path = dir / "afh_replace_logging_sink.txt";
  const auto report_path = dir / "afh_replace_logging_crash.txt";
  std::filesystem::remove(log_path);
  std::filesystem::remove(report_path);

  // Nothing has claimed the sink in every build, and a host logger at
  // static-init time can't know whether this one has.
  const auto claimed = log_sink_fn;
  log_sink_fn = nullptr;
  forward_to_log_sink("[INFO]", "nobody is listening yet");
  log_sink_fn = claimed;
  check(claimed != nullptr, "forwarding to no sink is survivable");

  crash::install(report_path.string().c_str());

  // Before the file opens, which is where a startup failure lives.
  log_info("early host line {}", 1);
  log_warn("early host warning");
  log_trace("a level the host compiled away");
  EntityCollection collection;
  collection.add_singleton<Score>(); // the library's own log_info
  collection.cleanup();

  log_file::open(log_path.string().c_str());
  log_info("after the file opened");

  const std::string file = read_all(log_path);
  check(has(file, "[INFO] early host line 1"),
        "a host line logged before open() buffered and replayed");
  check(has(file, "[WARN] early host warning"), "its level came with it");
  check(has(file, "Registered singleton"),
        "a library line reached the file through the host's macros");
  check(has(file, "after the file opened"), "and lines after open() land too");
  check(file.find("early host line") < file.find("Registered singleton") &&
            file.find("Registered singleton") < file.find("after the file"),
        "in the order they were logged");
  check(!has(file, "compiled away"),
        "a level the host compiled away reaches neither consumer");
  check(has(host_console(), "early host line 1"),
        "the host still owns its own console");

  // The crash tail, on a real abort rather than a call to the writer.
  std::fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    alarm(10);
    log_error("last words before the abort");
    std::abort();
  }
  int status = 0;
  waitpid(pid, &status, 0);
  const std::string report = read_all(report_path);
  const std::string file_after = read_all(log_path);
  check(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT,
        "the child still dies of the abort");
  check(has(report, "recent log"), "the report carries a log tail at all");
  check(has(report, "early host line 1") && has(report, "Registered singleton"),
        "the tail has host and library lines from before the file opened");
  check(has(report, "last words before the abort"),
        "and the line the host logged on its way down");
  check(has(file_after, "last words before the abort") &&
            has(file_after, "afterhours crash"),
        "crash lines land in the log file, since the report writes to the sink");
  check(!has(host_console(), "afterhours crash"),
        "but not in the host's console, since the report skips log_error");

  crash::uninstall();
  log_file::close();
  std::filesystem::remove(log_path);
  std::filesystem::remove(report_path);

  std::printf("replace_logging_sink: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}

// logging_error_aborts_test.cpp
// Built with AFTER_HOURS_LOG_ERROR_ABORTS (see tests/Makefile). The knob
// restores the asserting logger some games gave up when they adopted this
// one, so the test has to watch a process actually die: a forked child
// logs the error, the parent reads the line back through a pipe the sink
// wrote to, and checks the child went down with SIGABRT rather than
// returning or exiting.

#include <cstdio>
#include <cstring>
#include <string>

#include <sys/wait.h>
#include <unistd.h>

#include <afterhours/src/logging.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static int sink_fd = -1;
static void pipe_sink(const char *level, const char *message) {
  if (sink_fd < 0) return;
  const std::string line = std::string(level) + " " + message + "\n";
  const ssize_t ignored = ::write(sink_fd, line.data(), line.size());
  (void)ignored;
}

int main() {
#if !defined(AFTER_HOURS_LOG_ERROR_ABORTS)
  fprintf(stderr, "this test must be built with the knob\n");
  return 1;
#else
  // Routed backend errors arrive through log_v, and nobody asked for
  // raylib to kill the game. If this aborted, the test wouldn't get here.
  log_v(LogSeverity::LOG_ERROR, std::string_view{"routed backend error"});
  check(true, "log_v at LOG_ERROR does not abort");
  log_info("before the fork");
  check(true, "info lines don't abort either");

  std::fflush(nullptr); // or the child re-prints the buffered lines
  int fds[2];
  if (::pipe(fds) != 0) {
    fprintf(stderr, "pipe failed\n");
    return 1;
  }
  const pid_t pid = ::fork();
  if (pid == 0) {
    ::close(fds[0]);
    sink_fd = fds[1];
    log_sink_fn = &pipe_sink;
    set_log_source_location(true);
    log_error("fatal on request {}", 13);
    // Only reached if the knob didn't abort, which the parent must see.
    const char *survived = "SURVIVED\n";
    const ssize_t ignored = ::write(sink_fd, survived, strlen(survived));
    (void)ignored;
    _exit(0);
  }
  ::close(fds[1]);
  std::string got;
  char buf[512];
  ssize_t n;
  while ((n = ::read(fds[0], buf, sizeof(buf))) > 0) got.append(buf, n);
  ::close(fds[0]);
  int status = 0;
  ::waitpid(pid, &status, 0);

  check(got.find("[ERROR] ") == 0,
        "the sink got the error line before the abort");
  check(got.find("logging_error_aborts_test.cpp:") != std::string::npos,
        "the fatal line carries its source location when asked");
  check(got.find(": fatal on request 13\n") != std::string::npos,
        "the message itself is whole, not truncated by the abort");
  check(got.find("SURVIVED") == std::string::npos,
        "log_error didn't return");
  check(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT,
        "the child died with SIGABRT, not an exit code");
  printf("logging_error_aborts_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
#endif
}

#include <algorithm>
#include <array>
#include <barrier>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <sys/wait.h>
#include <unistd.h>

#include <afterhours/ah.h>

using namespace afterhours;

static_assert(max_num_components == 16,
              "build this test through tests/Makefile, which turns "
              "AFTER_HOURS_MAX_COMPONENTS down to 16 for it");

namespace {

int checks = 0;
int failures = 0;
void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

template <int N> struct Slot : BaseComponent { int value = N; };
struct OneTooMany : BaseComponent { int value = -1; };

template <size_t... Ns> bool fill_every_slot(Entity &e, std::index_sequence<Ns...>) {
  const std::array<ComponentID, sizeof...(Ns)> ids{
      components::get_type_id<Slot<Ns>>()...};
  std::array<ComponentID, sizeof...(Ns)> sorted = ids;
  std::sort(sorted.begin(), sorted.end());
  for (size_t i = 0; i < sorted.size(); i++)
    if (sorted[i] != i)
      return false;
  (e.addComponent<Slot<Ns>>(), ...);
  return ((e.get<Slot<Ns>>().value == static_cast<int>(Ns)) && ...);
}

int overflow_child() {
  Entity e;
  if (!fill_every_slot(e, std::make_index_sequence<max_num_components>{})) {
    std::printf("below-limit BROKEN\n");
    std::fflush(stdout);
    return 2;
  }
  std::printf("below-limit ok: 16 distinct ids, entity holds all 16\n");
  std::fflush(stdout);

  const ComponentID id = components::get_type_id<OneTooMany>();
  std::printf("survived overflow with aliased id %zu\n", id);
  std::fflush(stdout);
  return 0;
}

struct ChildResult {
  int status = 0;
  std::string output;
};

ChildResult run_overflow_child(const char *self) {
  int pipe_fds[2];
  if (pipe(pipe_fds) != 0)
    return {};
  std::fflush(stdout);
  const pid_t pid = fork();
  if (pid == 0) {
    dup2(pipe_fds[1], STDOUT_FILENO);
    dup2(pipe_fds[1], STDERR_FILENO);
    close(pipe_fds[0]);
    close(pipe_fds[1]);
    execl(self, self, "--overflow-child", static_cast<char *>(nullptr));
    _exit(127); // exec failed; the parent reports it as a failed check
  }
  close(pipe_fds[1]);
  std::string output;
  char buffer[512];
  for (ssize_t n = read(pipe_fds[0], buffer, sizeof(buffer)); n > 0;
       n = read(pipe_fds[0], buffer, sizeof(buffer)))
    output.append(buffer, static_cast<size_t>(n));
  close(pipe_fds[0]);
  int status = 0;
  waitpid(pid, &status, 0);
  return {status, output};
}

constexpr int kThreads = 8;
constexpr int kRacedTypes = 12;

template <size_t... Ns>
std::array<ComponentID (*)(), sizeof...(Ns)>
id_getters(std::index_sequence<Ns...>) {
  return {[] { return components::get_type_id<Slot<Ns>>(); }...};
}

void concurrent_first_use() {
  const auto getters = id_getters(std::make_index_sequence<kRacedTypes>{});
  std::array<std::array<ComponentID, kRacedTypes>, kThreads> seen{};
  std::barrier gate(kThreads);
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; t++) {
    threads.emplace_back([&, t] {
      gate.arrive_and_wait();
      for (int i = 0; i < kRacedTypes; i++) {
        const int type = (i + t) % kRacedTypes;
        seen[static_cast<size_t>(t)][static_cast<size_t>(type)] =
            getters[static_cast<size_t>(type)]();
      }
    });
  }
  for (auto &thread : threads)
    thread.join();

  bool agree = true;
  for (int t = 1; t < kThreads; t++)
    agree &= seen[static_cast<size_t>(t)] == seen[0];
  check(agree, "every thread saw the same id for every type");

  std::array<ComponentID, kRacedTypes> sorted = seen[0];
  std::sort(sorted.begin(), sorted.end());
  check(std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end(),
        "concurrent first use handed out distinct ids");
  check(sorted.front() < max_num_components &&
            sorted.back() < max_num_components,
        "every raced id is under the limit");

  bool stable = true;
  for (int i = 0; i < kRacedTypes; i++)
    stable &= getters[static_cast<size_t>(i)]() ==
              seen[0][static_cast<size_t>(i)];
  check(stable, "ids stay put after the race");

  Entity e;
  e.addComponent<Slot<0>>();
  e.addComponent<Slot<11>>();
  check(e.get<Slot<0>>().value == 0 && e.get<Slot<11>>().value == 11,
        "components raced into existence don't share a slot");
}

} // namespace

int main(int argc, char **argv) {
  if (argc > 1 && std::strcmp(argv[1], "--overflow-child") == 0)
    return overflow_child();

  const ChildResult child = run_overflow_child(argv[0]);
  std::printf("  child said: %s", child.output.c_str());
  check(child.output.find("below-limit ok") != std::string::npos,
        "ids below the limit are unaffected");
  check(WIFSIGNALED(child.status) && WTERMSIG(child.status) == SIGABRT,
        "asking for one type too many aborts instead of aliasing");
  check(child.output.find("survived overflow") == std::string::npos,
        "the overflowing type never receives an id");
  check(child.output.find("OneTooMany") != std::string::npos,
        "the message names the type that overflowed");
  check(child.output.find("16") != std::string::npos &&
            child.output.find("AFTER_HOURS_MAX_COMPONENTS") !=
                std::string::npos,
        "the message names the limit and the define that raises it");

  concurrent_first_use();

  std::printf("component_id_overflow_test: %d/%d\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}

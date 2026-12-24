#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/src/core/cached_singleton.h>

#include <cstdio>
#include <format>
#include <string>
#include <vector>

using namespace afterhours;

namespace {

int run = 0;
int passed = 0;

void check(bool ok, const char *what) {
  ++run;
  if (ok) {
    ++passed;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

std::vector<std::string> &captured() {
  static std::vector<std::string> lines;
  return lines;
}

std::vector<std::string> missing_lines() {
  std::vector<std::string> out;
  for (const auto &line : captured())
    if (line.find("missing value for component") != std::string::npos)
      out.push_back(line);
  return out;
}

struct Toast : BaseComponent {};
struct Audio : BaseComponent {};
struct Cache : BaseComponent {};
struct Pair : BaseComponent {};
struct Present : BaseComponent {
  int value = 7;
};

void early_toast_lookup(EntityCollection &collection, int &line) {
  line = __LINE__ + 1;
  (void)collection.get_singleton_cmp<Toast>();
}

} // namespace

int main() {
  log_sink_fn = [](const char *, const char *message) {
    captured().emplace_back(message);
  };
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);

  int toast_line = 0;
  early_toast_lookup(collection, toast_line);
  (void)collection.get_singleton_cmp<Toast>();
  (void)collection.get_singleton<Toast>();
  auto lines = missing_lines();
  check(lines.size() == 1, "missing singleton warns once per type");
  if (!lines.empty()) {
    check(lines[0].find("singleton_caller_test.cpp") != std::string::npos,
          "warning names the calling file");
    check(lines[0].find(std::format(":{} in ", toast_line)) !=
              std::string::npos,
          "warning names the first calling line, not a later one");
    check(lines[0].find("early_toast_lookup") != std::string::npos,
          "warning names the calling function");
    check(lines[0].find("entity_collection.h") == std::string::npos,
          "warning does not point at the library forwarder");
  }

  captured().clear();
  const int audio_line = __LINE__ + 1;
  (void)EntityHelper::get_singleton_cmp<Audio>();
  lines = missing_lines();
  check(lines.size() == 1, "a second type gets its own warning");
  if (!lines.empty())
    check(lines[0].find(std::format(":{} in ", audio_line)) !=
              std::string::npos,
          "EntityHelper forwards the app call site");

  captured().clear();
  CachedSingleton<Cache> cache;
  const int cache_line = __LINE__ + 1;
  check(cache.get() == nullptr, "cached missing singleton is still null");
  lines = missing_lines();
  check(lines.size() == 1, "cached lookup warns");
  if (!lines.empty())
    check(lines[0].find(std::format(":{} in ", cache_line)) !=
              std::string::npos,
          "CachedSingleton forwards the app call site");

  captured().clear();
  const int pair_line = __LINE__ + 1;
  (void)collection.get_unique<Pair>();
  lines = missing_lines();
  check(lines.size() == 1, "get_unique warns for its missing member");
  if (!lines.empty())
    check(lines[0].find(std::format(":{} in ", pair_line)) !=
              std::string::npos,
          "get_unique forwards the app call site");

  Entity &host = collection.createEntity();
  host.addComponent<Present>();
  collection.registerSingleton<Present>(host);
  captured().clear();
  check(collection.get_singleton_cmp<Present>()->value == 7,
        "a registered singleton still resolves");
  check(missing_lines().empty(), "a registered singleton does not warn");
  check(&get_singleton<Present>() == collection.get_singleton_cmp<Present>(),
        "the free get_singleton still resolves");

  EntityHelper::set_default_collection(nullptr);
  log_sink_fn = nullptr;
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

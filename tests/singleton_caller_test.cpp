#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/src/core/cached_singleton.h>

#include <cstdio>
#include <format>
#include <string>
#include <vector>

using namespace afterhours;

namespace {

int run = 0, passed = 0;
std::vector<std::string> captured;

void check(bool ok, const char *what) {
  ++run;
  if (ok)
    ++passed;
  else
    std::fprintf(stderr, "  FAIL: %s\n", what);
}

std::vector<std::string> missing_lines() {
  std::vector<std::string> out;
  for (const auto &line : captured)
    if (line.find("missing value for component") != std::string::npos)
      out.push_back(line);
  return out;
}

std::string only_missing(const char *what) {
  const auto lines = missing_lines();
  check(lines.size() == 1, what);
  return lines.empty() ? std::string{} : lines[0];
}

bool at_line(const std::string &warning, int line) {
  return warning.find(std::format(":{} in ", line)) != std::string::npos;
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
    captured.emplace_back(message);
  };
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);

  int toast_line = 0;
  early_toast_lookup(collection, toast_line);
  (void)collection.get_singleton_cmp<Toast>();
  (void)collection.get_singleton<Toast>();
  std::string warning = only_missing("missing singleton warns once per type");
  check(warning.find("singleton_caller_test.cpp") != std::string::npos,
        "warning names the calling file");
  check(at_line(warning, toast_line),
        "warning names the first calling line, not a later one");
  check(warning.find("early_toast_lookup") != std::string::npos,
        "warning names the calling function");
  check(warning.find("entity_collection.h") == std::string::npos,
        "warning does not point at the library forwarder");

  captured.clear();
  const int audio_line = __LINE__ + 1;
  (void)EntityHelper::get_singleton_cmp<Audio>();
  check(at_line(only_missing("a second type gets its own warning"), audio_line),
        "EntityHelper forwards the app call site");

  captured.clear();
  CachedSingleton<Cache> cache;
  const int cache_line = __LINE__ + 1;
  check(cache.get() == nullptr, "cached missing singleton is still null");
  check(at_line(only_missing("cached lookup warns"), cache_line),
        "CachedSingleton forwards the app call site");

  captured.clear();
  const int pair_line = __LINE__ + 1;
  (void)collection.get_unique<Pair>();
  check(at_line(only_missing("get_unique warns for its missing member"),
                pair_line),
        "get_unique forwards the app call site");

  Entity &host = collection.createEntity();
  host.addComponent<Present>();
  collection.registerSingleton<Present>(host);
  captured.clear();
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

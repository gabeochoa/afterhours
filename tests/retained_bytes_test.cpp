#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/src/core/retained_bytes.h>

#include <cstdio>
#include <limits>
#include <string>
#include <vector>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;
static void check(bool c, const char *what) {
  checks_run++;
  if (c) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s\n", what);
}

// claimed stands in for the heap a real callback would walk, so the
// arithmetic can be asserted exactly; text exercises the real helper.
struct Transcript : BaseComponent {
  uint64_t claimed = 0;
  std::string text;
};
struct Mystery : BaseComponent {
  std::string payload = std::string(500, 'm');
};
struct Small : BaseComponent { int value = 0; };

static retained::Registry registry_for(int *calls = nullptr) {
  retained::Registry registry;
  registry.add<Transcript>([calls](const Transcript &t) {
    if (calls) (*calls)++;
    return t.claimed + retained::heap_bytes(t.text);
  });
  registry.add<Small>([](const Small &) { return uint64_t{16}; });
  return registry;
}

static void live_pending_and_unknown() {
  EntityCollection ec;
  int calls = 0;
  auto registry = registry_for(&calls);
  Entity &a = ec.createEntity();
  a.addComponent<Transcript>().claimed = 1000;
  a.addComponent<Mystery>();
  Entity &b = ec.createEntity();
  b.addComponent<Transcript>().claimed = 500;
  b.addComponent<Small>();
  ec.cleanup(); // merge
  Entity &pending = ec.createEntity();
  pending.addComponent<Small>();
  check(calls == 0,
        "creation and cleanup never consult the registry: no frame cost");

  const auto snap = registry.snapshot(ec);
  check(calls == 2, "a snapshot measures each present instance once");
  check(snap.live_entities == 3 && snap.pending_entities == 1,
        "pending entities are live, and said to be pending");
  const auto *transcript =
      snap.find(components::get_type_id<Transcript>());
  check(transcript && transcript->known() && !transcript->name.empty(),
        "a registered type carries its name");
  check(transcript && transcript->live.components == 2 &&
            transcript->live.bytes == 1500,
        "live bytes come from the callback, summed per type");
  check(snap.live_bytes() == 1500 + 32, "the total is known bytes only");
  const auto *mystery = snap.find(components::get_type_id<Mystery>());
  check(mystery && !mystery->known() && mystery->name.empty(),
        "an unregistered type is unknown, with no invented name");
  check(mystery && mystery->live.components == 1 && !mystery->live.bytes,
        "unknown bytes are empty, not sizeof and not zero");
  check(snap.unknown_types() == 1 && snap.unknown_components() == 1,
        "the unknowns are countable beside every total");
  check(snap.pooled_bytes() == 0 && snap.external_bytes() == 0,
        "nothing pooled or external yet");

  // Taking another snapshot changes nothing and reads the same.
  const auto again = registry.snapshot(ec);
  check(again.live_bytes() == snap.live_bytes() &&
            again.live_entities == 3,
        "a snapshot doesn't mutate what it measures");
  // An empty registry still counts, and knows nothing.
  const auto blind = retained::Registry{}.snapshot(ec);
  check(blind.live_entities == 3 && blind.live_bytes() == 0 &&
            blind.unknown_components() == 5,
        "nobody registered means counts with unknown bytes");
}

static void pooled_payload_is_not_free() {
  EntityCollection ec;
  ec.reserve_entities(2);
  auto registry = registry_for();
  Entity &e = ec.createEntity();
  e.addComponent<Transcript>().claimed = 4000;
  ec.cleanup();

  e.cleanup = true;
  const auto doomed = registry.snapshot(ec);
  check(doomed.live_entities == 0 &&
            doomed.awaiting_cleanup_entities == 1 &&
            doomed.awaiting_cleanup_bytes() == 4000,
        "marked but unswept is neither live nor gone");

  ec.cleanup(); // the ordinary sweep pools the shell, components and all
  const auto snap = registry.snapshot(ec);
  check(snap.live_entities == 0 && snap.live_bytes() == 0, "nothing live");
  check(snap.pooled_shells == 2, "both reserved shells are in the pool");
  check(snap.pooled_shells_with_components == 1,
        "only the swept shell still carries a payload");
  check(snap.pooled_bytes() == 4000,
        "components left on a pooled shell still count as retained");
  const auto *row = snap.find(components::get_type_id<Transcript>());
  check(row && row->pooled.components == 1 && row->live.components == 0,
        "the row says which state the bytes are in");

  Entity &recycled = ec.createEntity(); // recycle() is what frees them
  recycled.addComponent<Small>();
  const auto after = registry.snapshot(ec);
  check(after.pooled_bytes() == 0 && after.live_bytes() == 16,
        "recycling the shell is when the payload really goes");
}

static void aliased_and_external() {
  EntityCollection owner, alias;
  auto registry = registry_for();
  Entity &root = owner.createEntity();
  root.addComponent<Transcript>().claimed = 700;
  // The way utilities.h shares the UI root with the default collection.
  alias.temp_entities.push_back(owner.temp_entities.back());
  owner.cleanup();

  uint64_t cache_bytes = 12345;
  check(registry.add_external("transcript cache",
                              [&] { return cache_bytes; }),
        "a system cache registers by name");
  Arena arena(4096);
  check(arena.allocate(100) != nullptr, "arena allocates");
  check(registry.add_arena("frame arena", arena), "an arena registers");
  check(!registry.add_external("frame arena", [] { return 1; }),
        "external names are unique");
  check(!registry.add_external("", [] { return 1; }), "a name is required");

  const auto theirs = registry.snapshot(alias);
  check(theirs.live_entities == 0 && theirs.aliased_entities == 1,
        "an aliased entity isn't live in the collection that borrows it");
  check(theirs.live_bytes() == 0 && theirs.aliased_bytes() == 700,
        "summing two collections can't bill the root twice");
  check(registry.snapshot(owner).live_bytes() == 700, "the owner bills it");

  const auto snap = registry.snapshot(owner);
  check(snap.external.size() == 2, "both external rows are present");
  check(snap.external[0].name == "transcript cache" &&
            snap.external[0].bytes == 12345 && !snap.external[0].used,
        "a cache reports what its callback says, at snapshot time");
  check(snap.external[1].bytes == arena.capacity() &&
            snap.external[1].used == arena.used(),
        "an arena retains its capacity, with used beside it");
  check(snap.external[1].bytes > 100,
        "the arena's unused tail isn't reported as free");
  check(snap.external_bytes() == 12345 + arena.capacity(),
        "external bytes total apart from the ECS");
  cache_bytes = 10;
  check(registry.snapshot(owner).external[0].bytes == 10,
        "external sources are measured when asked, not when registered");
}

static void registration_and_helpers() {
  retained::Registry registry;
  check(registry.empty(), "a fresh registry is empty");
  check(registry.add<Small>([](const Small &) { return uint64_t{16}; }),
        "first registration wins");
  check(!registry.add<Small>([](const Small &) { return uint64_t{999}; }),
        "a second module can't redefine a type's numbers");
  check(registry.registered<Small>() && !registry.registered<Mystery>(),
        "registered() answers per type");

  check(retained::heap_bytes(std::string("hi")) == 0,
        "short-string storage was never allocated");
  const std::string big(500, 'x');
  check(retained::heap_bytes(big) == big.capacity() + 1,
        "a heap string bills its capacity, not its length");
  std::vector<int> values;
  values.reserve(64);
  values.push_back(1);
  check(retained::heap_bytes(values) == 64 * sizeof(int),
        "a vector bills capacity, because that's what's retained");
  check(retained::heap_bytes(std::vector<int>{}) == 0, "empty is empty");

  // A callback that over-claims saturates instead of wrapping small.
  retained::Registry huge;
  huge.add<Transcript>([](const Transcript &) {
    return std::numeric_limits<uint64_t>::max() - 10;
  });
  EntityCollection ec;
  ec.createEntity().addComponent<Transcript>();
  ec.createEntity().addComponent<Transcript>();
  check(huge.snapshot(ec).live_bytes() ==
            std::numeric_limits<uint64_t>::max(),
        "totals saturate rather than wrap");
}

int main() {
  live_pending_and_unknown();
  pooled_payload_is_not_free();
  aliased_and_external();
  registration_and_helpers();
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run && checks_run > 0 ? 0 : 1;
}

#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/src/plugins/random.h>

#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

using namespace afterhours;
using HasRngStreams = random_plugin::HasRngStreams;

static int run = 0, passed = 0;
static void check(bool c, const char *e, int line) {
  run++;
  if (c)
    passed++;
  else
    fprintf(stderr, "  FAIL: %s (line %d)\n", e, line);
}
#define CHECK(e) check((e), #e, __LINE__)

static std::vector<int> draw(RNGStream &stream, int count = 16) {
  std::vector<int> out;
  for (int i = 0; i < count; i++)
    out.push_back(stream.get_int(0, 1000000));
  return out;
}

static std::string token(std::string_view value) {
  return std::to_string(value.size()) + ":" + std::string(value);
}

int main() {
  // Derived seeds are a save format. These numbers changing means every
  // stream a save hasn't created yet reshuffles, so they're pinned here
  // rather than recomputed from the code that produces them.
  CHECK(HasRngStreams::derive_seed(12345, "shop") == 2632041716u);
  CHECK(HasRngStreams::derive_seed(12345, "battle") == 1351893105u);
  CHECK(HasRngStreams::derive_seed(12345, "loot") == 299192014u);

  {
    HasRngStreams a(std::uint32_t{12345}), b(std::uint32_t{12345});
    // Asked for in opposite orders, on purpose.
    const auto a_battle = draw(a.stream("battle"));
    const auto a_shop = draw(a.stream("shop"));
    const auto b_shop = draw(b.stream("shop"));
    const auto b_battle = draw(b.stream("battle"));
    CHECK(a_shop == b_shop);
    CHECK(a_battle == b_battle);
    CHECK(a_shop != a_battle);

    HasRngStreams other(std::uint32_t{12346});
    CHECK(draw(other.stream("shop")) != a_shop);
  }

  {
    // A stream added later, and drawn from heavily, doesn't move its
    // neighbours. That's the whole reason the seed comes from the name.
    HasRngStreams before(std::uint32_t{7}), after(std::uint32_t{7});
    const auto want_shop = draw(before.stream("shop"), 24);
    const auto want_battle = draw(before.stream("battle"), 24);
    (void)draw(after.stream("loot"), 200);
    CHECK(draw(after.stream("shop"), 24) == want_shop);
    (void)draw(after.stream("music"), 200);
    CHECK(draw(after.stream("battle"), 24) == want_battle);
  }

  {
    HasRngStreams live(std::string("run-12"));
    CHECK(live.master_seed() == RNGStream(std::string("run-12")).get_seed());
    (void)draw(live.stream("shop"), 37);
    (void)draw(live.stream("battle"), 5);
    (void)draw(live.stream("retired-system"), 11);
    const std::string saved = live.save();
    const auto want_shop = draw(live.stream("shop"), 20);
    const auto want_battle = draw(live.stream("battle"), 20);

    // The live component has moved on and grown a stream the save never had.
    (void)draw(live.stream("scratch"), 50);
    CHECK(live.load(saved));
    CHECK(draw(live.stream("shop"), 20) == want_shop);
    CHECK(draw(live.stream("battle"), 20) == want_battle);

    // Missing from the save means missing after the load. Asking again
    // derives it fresh, so it matches a component that never saw the save.
    CHECK(!live.has("scratch"));
    HasRngStreams fresh(live.master_seed());
    CHECK(draw(live.stream("scratch")) == draw(fresh.stream("scratch")));

    // A name this build never asks for still round-trips byte for byte.
    HasRngStreams older(std::uint32_t{1});
    CHECK(older.load(saved));
    CHECK(older.has("retired-system"));
    CHECK(older.save() == saved);
    CHECK(older.names() ==
          std::vector<std::string>({"battle", "retired-system", "shop"}));
  }

  {
    // A save written before "loot" existed.
    HasRngStreams old_build(std::uint32_t{99});
    (void)draw(old_build.stream("shop"), 13);
    const std::string saved = old_build.save();
    const auto want_shop = draw(old_build.stream("shop"), 20);

    HasRngStreams new_build(std::uint32_t{1});
    CHECK(new_build.load(saved));
    CHECK(!new_build.has("loot"));
    CHECK(draw(new_build.stream("shop"), 20) == want_shop);
    HasRngStreams fresh(std::uint32_t{99});
    CHECK(draw(new_build.stream("loot"), 20) == draw(fresh.stream("loot"), 20));
  }

  {
    HasRngStreams a(std::uint32_t{5}), b(std::uint32_t{5});
    (void)draw(a.stream("shop"), 3);
    (void)draw(a.stream("battle"), 3);
    (void)draw(b.stream("battle"), 3);
    (void)draw(b.stream("shop"), 3);
    CHECK(a.save() == b.save()); // insertion order isn't in the bytes

    CHECK(a.find("nope") == nullptr);
    CHECK(!a.has("nope")); // probing didn't create it
    bool threw = false;
    try {
      (void)a.stream("");
    } catch (const std::invalid_argument &) {
      threw = true;
    }
    CHECK(threw);

    // Names are bytes.
    const std::string weird = "loot table\nv2=rare:yes";
    (void)draw(a.stream(weird), 4);
    const auto want = draw(a.stream(weird));
    HasRngStreams restored(std::uint32_t{0});
    HasRngStreams source(std::uint32_t{5});
    (void)draw(source.stream(weird), 4);
    CHECK(restored.load(source.save()));
    CHECK(draw(restored.stream(weird)) == want);

    // Reseeding one stream by hand survives a save. Load restores state,
    // it doesn't re-derive and overwrite it.
    HasRngStreams reseeded(std::uint32_t{5});
    reseeded.stream("shop").set_seed(std::uint32_t{999});
    (void)draw(reseeded.stream("shop"), 9);
    const std::string text = reseeded.save();
    const auto expected = draw(reseeded.stream("shop"));
    CHECK(restored.load(text));
    CHECK(draw(restored.stream("shop")) == expected);

    reseeded.set_master_seed(std::uint32_t{6});
    CHECK(reseeded.names().empty());
    CHECK(reseeded.master_seed() == 6u);
  }

  {
    HasRngStreams live(std::uint32_t{42});
    (void)draw(live.stream("shop"), 8);
    const std::string before = live.save();
    const std::string state = RNGStream(std::uint32_t{1}).save();
    const std::vector<std::string> bad = {
        "",
        "afterhours-rng-streams/2\n42\n0\n",
        "afterhours-rng-streams/1\nx\n0\n",
        "afterhours-rng-streams/1\n4294967296\n0\n",
        "afterhours-rng-streams/1\n42\nx\n",
        "afterhours-rng-streams/1\n42\n1\n",
        "afterhours-rng-streams/1\n42\n1\n" + token("shop"),
        "afterhours-rng-streams/1\n42\n1\n" + token("") + token(state),
        "afterhours-rng-streams/1\n42\n1\n" + token("shop") + token("junk"),
        // The same name twice: one of them would silently win.
        "afterhours-rng-streams/1\n42\n2\n" + token("shop") + token(state) +
            token("shop") + token(state),
        before + "trailing",
        before.substr(0, before.size() - 20),
    };
    for (const std::string &text : bad) {
      CHECK(!live.load(text));
      CHECK(live.save() == before);
    }
    // An empty set is a real save, not a corrupt one.
    CHECK(live.load("afterhours-rng-streams/1\n42\n0\n"));
    CHECK(live.names().empty() && live.master_seed() == 42u);
  }

  {
    // Two worlds, one master seed, and the global engine left alone.
    RandomEngine::get().set_seed(std::uint32_t{555});
    RNGStream global_want(std::uint32_t{555});

    EntityCollection world_a, world_b, bare;
    SystemManager systems_a, systems_b;
    PluginContext ctx_a(systems_a, world_a), ctx_b(systems_b, world_b);
    ctx_a.use(RngStreamsPlugin{.master_seed = "run-12"});
    ctx_b.use(RngStreamsPlugin{.master_seed = "run-12"});
    // Installing twice doesn't reseed the world that already has one.
    ctx_a.use(RngStreamsPlugin{.master_seed = "something else"});

    CHECK(random_plugin::streams(bare) == nullptr);
    CHECK(random_plugin::stream(bare, "shop") == nullptr);
    HasRngStreams *a = random_plugin::streams(world_a);
    HasRngStreams *b = random_plugin::streams(world_b);
    CHECK(a != nullptr && b != nullptr && a != b);
    CHECK(a->master_seed() == b->master_seed());
    CHECK(!world_a.has_singleton<random_plugin::HasRandomSeed>());

    (void)draw(*random_plugin::stream(world_a, "shop"), 100);
    (void)draw(*random_plugin::stream(world_a, "battle"), 100);
    HasRngStreams fresh(std::string("run-12"));
    CHECK(draw(b->stream("shop")) == draw(fresh.stream("shop")));

    // The collection-free helpers follow the thread's bound collection.
    {
      EntityHelper::ScopedCollection scope(world_a);
      CHECK(random_plugin::streams() == a);
      CHECK(random_plugin::stream("shop") == &a->stream("shop"));
    }
    {
      EntityHelper::ScopedCollection scope(world_b);
      CHECK(random_plugin::streams() == b);
      CHECK(random_plugin::stream("shop") == &b->stream("shop"));
    }

    CHECK(draw(RandomEngine::get().stream()) == draw(global_want));
  }

  printf("%d/%d checks passed\n", passed, run);
  if (passed != run) {
    printf("SOME TESTS FAILED!\n");
    return 1;
  }
  printf("ALL TESTS PASSED.\n");
  return 0;
}

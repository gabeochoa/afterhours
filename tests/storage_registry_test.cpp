#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/src/plugins/storage_registry.h>

#include <charconv>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

using namespace afterhours;
using namespace afterhours::storage;

static int run = 0, passed = 0;
static void check(bool c, const char *e, int line) {
  run++;
  if (c)
    passed++;
  else
    fprintf(stderr, "  FAIL: %s (line %d)\n", e, line);
}
#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

namespace {

struct Health {
  int hp = 0, max_hp = 0;
  bool operator==(const Health &) const = default;
};
struct Team {
  int id = 0;
  std::string name;
  bool operator==(const Team &) const = default;
};
struct Wallet {
  int coins = 0;
  bool operator==(const Wallet &) const = default;
};
struct Shop {
  int rerolls = 0;
  std::string drinks;
  bool operator==(const Shop &) const = default;
};
struct Outcome {
  int damage = 0, kos = 0;
  bool operator==(const Outcome &) const = default;
};

std::optional<int> number(std::string_view text) {
  int value = 0;
  const auto r = std::from_chars(text.data(), text.data() + text.size(), value);
  if (text.empty() || r.ec != std::errc{} || r.ptr != text.data() + text.size())
    return std::nullopt;
  return value;
}

// "<int><sep><rest>", the shape most of these codecs use.
std::optional<std::pair<int, std::string_view>> head(std::string_view text,
                                                     char sep) {
  const auto at = text.find(sep);
  if (at == std::string_view::npos)
    return std::nullopt;
  const auto n = number(text.substr(0, at));
  return n ? std::optional(std::pair{*n, text.substr(at + 1)}) : std::nullopt;
}

std::optional<std::pair<int, int>> two(std::string_view text, char sep) {
  const auto first = head(text, sep);
  const auto second = first ? number(first->second) : std::nullopt;
  return second ? std::optional(std::pair{first->first, *second})
                : std::nullopt;
}

template <typename Fn> bool throws(Fn &&fn) {
  try {
    fn();
  } catch (const std::invalid_argument &) {
    return true;
  }
  return false;
}

Codec<Health> health_codec() {
  return Codec<Health>(
      2,
      [](const Health &h) {
        return std::to_string(h.hp) + "/" + std::to_string(h.max_hp);
      },
      [](std::string_view text) -> std::optional<Health> {
        const auto hp = two(text, '/');
        return hp ? std::optional(Health{hp->first, hp->second})
                  : std::nullopt;
      },
      {[](std::string_view v1) -> std::optional<std::string> {
        return number(v1) ? std::optional(std::string(v1) + "/100")
                           : std::nullopt;
      }});
}

CodecRegistry game_codecs() {
  CodecRegistry registry;
  (void)registry.add<Health>("health", health_codec());
  (void)registry.add<Team>(
      "team", Codec<Team>(1,
                          [](const Team &t) {
                            return std::to_string(t.id) + ";" + t.name;
                          },
                          [](std::string_view text) -> std::optional<Team> {
                            const auto t = head(text, ';');
                            return t ? std::optional(
                                           Team{t->first, std::string(t->second)})
                                     : std::nullopt;
                          }));
  (void)registry.add<Wallet>(
      "wallet",
      Codec<Wallet>(1, [](const Wallet &w) { return std::to_string(w.coins); },
                    [](std::string_view text) -> std::optional<Wallet> {
                      const auto coins = number(text);
                      return coins ? std::optional(Wallet{*coins}) : std::nullopt;
                    }));
  (void)registry.add<Shop>(
      "shop",
      Codec<Shop>(1,
                  [](const Shop &s) {
                    return std::to_string(s.rerolls) + "\n" + s.drinks;
                  },
                  [](std::string_view text) -> std::optional<Shop> {
                    const auto sh = head(text, '\n');
                    return sh ? std::optional(
                                    Shop{sh->first, std::string(sh->second)})
                              : std::nullopt;
                  }));
  (void)registry.add<Outcome>(
      "outcome",
      Codec<Outcome>(1,
                     [](const Outcome &o) {
                       return std::to_string(o.damage) + "," +
                              std::to_string(o.kos);
                     },
                     [](std::string_view text) -> std::optional<Outcome> {
                       const auto o = two(text, ',');
                       return o ? std::optional(Outcome{o->first, o->second})
                                : std::nullopt;
                     }));
  return registry;
}

struct World {
  std::unordered_map<EntityHandle, std::string> ids;
  std::vector<snapshot::EntityRecord> entities;
  std::vector<snapshot::ComponentRecord<Health>> health;
  std::vector<snapshot::ComponentRecord<Team>> team;
  std::vector<snapshot::ComponentRecord<Wallet>> wallet;
  std::vector<snapshot::ComponentRecord<Shop>> shop;
  std::vector<snapshot::ComponentRecord<Outcome>> outcome;

  World() {
    const char *names[] = {"alpha", "bravo", "charlie"};
    for (std::uint32_t i = 0; i < 3; i++) {
      const EntityHandle h{i + 40, 1};
      ids[h] = names[i];
      TagBitset tags;
      if (i == 1)
        tags.set(3);
      entities.push_back({.handle = h,
                          .entity_type = 7,
                          .tags = tags,
                          .cleanup = i == 2});
    }
    const EntityHandle a{40, 1}, b{41, 1}, c{42, 1};
    health = {{a, {80, 100}}, {b, {55, 90}}, {c, {12, 60}}};
    team = {{a, {1, "kitchen"}}, {b, {1, "kitchen"}}, {c, {2, "rivals"}}};
    wallet = {{a, {777001}}, {b, {30}}};
    shop = {{a, {2, std::string("secret-cola\0fizz\nrare", 21)}}};
    outcome = {{a, {555001, 3}}, {b, {120, 1}}};
  }

  [[nodiscard]] auto identity_of() const {
    return [this](const EntityHandle &h) { return ids.at(h); };
  }
};

Status offer_all(ProfileWriter &writer, const World &world) {
  const auto identity_of = world.identity_of();
  if (auto s = writer.add<Health>("health", world.health, identity_of); !s)
    return s;
  if (auto s = writer.add<Team>("team", world.team, identity_of); !s)
    return s;
  if (auto s = writer.add<Wallet>("wallet", world.wallet, identity_of); !s)
    return s;
  if (auto s = writer.add<Shop>("shop", world.shop, identity_of); !s)
    return s;
  return writer.add<Outcome>("outcome", world.outcome, identity_of);
}

ProfileSnapshot build(const CodecRegistry &registry, const World &world,
                      SnapshotProfile profile) {
  ProfileWriter writer(
      registry, std::move(profile),
      snapshot::canonicalize(world.entities, world.identity_of()));
  const Status offered = offer_all(writer, world);
  CHECK(offered.ok());
  const auto read = ProfileSnapshot::decode(writer.finish().encode());
  CHECK(read.ok());
  return read.value.value_or(ProfileSnapshot{});
}

template <typename T>
std::optional<T> at(const Result<std::vector<std::pair<std::string, T>>> &values,
                    const std::string &identity) {
  if (!values.value)
    return std::nullopt;
  for (const auto &[name, value] : *values.value)
    if (name == identity)
      return value;
  return std::nullopt;
}

} // namespace

int main() {
  CodecRegistry registry = game_codecs();

  CHECK(registry.names() == std::vector<std::string>(
                                {"health", "outcome", "shop", "team", "wallet"}));
  CHECK(registry.contains("health") && !registry.contains("helth"));
  CHECK(registry.add<Health>("health", health_codec()).error ==
        Error::DuplicateName);
  CHECK(registry.add<Health>("", health_codec()).error == Error::InvalidName);
  CHECK(registry.get<Health>("helth").error == Error::UnknownName);
  {
    const auto wrong = registry.get<Wallet>("health");
    CHECK(wrong.error == Error::WrongType && wrong.codec == nullptr);
    CHECK(wrong.message.find("Health") != std::string::npos);
    CHECK(wrong.message.find("Wallet") != std::string::npos);
    const auto right = registry.get<Health>("health");
    CHECK(right.ok() && right->current_version() == 2);
    CodecRegistry growing = game_codecs();
    const auto *before = growing.get<Health>("health").codec;
    (void)growing.add<Wallet>("spare", *growing.get<Wallet>("wallet").codec);
    CHECK(growing.get<Health>("health").codec == before);
  }

  const World world;
  const ProfileSnapshot battle =
      build(registry, world, {"battle", {"health", "team"}});
  const ProfileSnapshot save =
      build(registry, world, {"save", {"health", "team", "wallet", "shop"}});
  const ProfileSnapshot report =
      build(registry, world, {"report", {"health", "team", "outcome"}});

  for (const ProfileSnapshot *doc : {&battle, &save, &report}) {
    CHECK(at(doc->extract<Health>(registry, "health"), "alpha") ==
          Health{80, 100});
    CHECK(at(doc->extract<Health>(registry, "health"), "charlie") ==
          Health{12, 60});
    CHECK(at(doc->extract<Team>(registry, "team"), "charlie") ==
          Team{2, "rivals"});
    CHECK(doc->snap.entities.size() == 3);
    CHECK(doc->snap.entities[1].tags.test(3));
    CHECK(doc->snap.entities[2].cleanup);
  }
  CHECK(at(save.extract<Wallet>(registry, "wallet"), "alpha") ==
        Wallet{777001});
  CHECK(at(save.extract<Shop>(registry, "shop"), "alpha") ==
        Shop{2, std::string("secret-cola\0fizz\nrare", 21)});
  CHECK(!at(save.extract<Wallet>(registry, "wallet"), "charlie"));
  CHECK(save.extract<Wallet>(registry, "wallet").value->size() == 2);
  CHECK(at(report.extract<Outcome>(registry, "outcome"), "alpha") ==
        Outcome{555001, 3});

  CHECK(battle.extract<Wallet>(registry, "wallet").error ==
        Error::NotInProfile);
  CHECK(report.extract<Shop>(registry, "shop").error == Error::NotInProfile);
  CHECK(save.extract<Outcome>(registry, "outcome").error ==
        Error::NotInProfile);
  CHECK(battle.encode().find("777001") == std::string::npos);
  CHECK(battle.encode().find("secret-cola") == std::string::npos);
  CHECK(battle.encode().find("555001") == std::string::npos);
  CHECK(save.encode().find("555001") == std::string::npos);
  CHECK(battle.profile == "battle");
  CHECK(battle.components == std::vector<std::string>({"health", "team"}));

  {
    const ProfileSnapshot again =
        build(registry, world, {"battle", {"health", "team"}});
    CHECK(again.encode() == battle.encode());
    CHECK(again.snap.hash() == battle.snap.hash());

    World hurt;
    hurt.health[1].value.hp = 54;
    const ProfileSnapshot changed =
        build(registry, hurt, {"battle", {"health", "team"}});
    const auto difference =
        snapshot::first_difference(battle.snap, changed.snap);
    CHECK(difference.has_value() && difference->identity == "bravo" &&
          difference->field == "health.value");
  }

  {
    ProfileWriter writer(
        registry, {"battle", {"health", "team"}},
        snapshot::canonicalize(world.entities, world.identity_of()));
    CHECK(writer.add<Health>("helth", world.health, world.identity_of())
              .error == Error::UnknownName);
    CHECK(writer.add<Health>("wallet", world.health, world.identity_of())
              .error == Error::WrongType);
    CHECK(writer.add<Health>("health", world.health, world.identity_of()).ok());
    CHECK(writer.add<Health>("health", world.health, world.identity_of())
              .error == Error::AlreadyAdded);
    CHECK(writer.add<Wallet>("wallet", world.wallet, world.identity_of()).ok());
    CHECK(writer.add<Wallet>("wallet", world.wallet, world.identity_of()).ok());

    CHECK(throws(
        [&] { ProfileWriter x(registry, {"battle", {"health"}}, save.snap); }));
    CHECK(throws([] { const SnapshotProfile x("battle", {"health", "health"}); }));
  }

  {
    std::string damaged = save.encode();
    damaged[damaged.size() - 3] =
        damaged[damaged.size() - 3] == 'a' ? 'b' : 'a';
    CHECK(ProfileSnapshot::decode(damaged).error == Error::Corrupt);
    CHECK(ProfileSnapshot::decode(save.encode().substr(0, 40)).error ==
          Error::Corrupt);
    CHECK(ProfileSnapshot::decode("hello").error == Error::Corrupt);

    ProfileSnapshot smuggled = battle;
    smuggled.snap.entities[0].fields.emplace_back("wallet.value", "777001");
    const auto refused = ProfileSnapshot::decode(smuggled.encode());
    CHECK(refused.error == Error::Corrupt);
    CHECK(refused.message.find("wallet.value") != std::string::npos);

    ProfileSnapshot repeated = battle;
    repeated.components = {"health", "health"};
    CHECK(ProfileSnapshot::decode(repeated.encode()).error == Error::Corrupt);

    CHECK(battle.extract<Wallet>(registry, "health").error ==
          Error::WrongType);
    const CodecRegistry empty;
    CHECK(battle.extract<Health>(empty, "health").error == Error::UnknownName);
  }

  {
    CodecRegistry old_build;
    (void)old_build.add<Health>(
        "health",
        Codec<Health>(1, [](const Health &h) { return std::to_string(h.hp); },
                      [](std::string_view text) -> std::optional<Health> {
                        const auto hp = number(text);
                        return hp ? std::optional(Health{*hp, 0}) : std::nullopt;
                      }));
    ProfileWriter writer(
        old_build, {"save", {"health"}},
        snapshot::canonicalize(world.entities, world.identity_of()));
    CHECK(writer.add<Health>("health", world.health, world.identity_of()).ok());
    const auto read = ProfileSnapshot::decode(writer.finish().encode());
    CHECK(read.ok());
    CHECK(at(read.value->extract<Health>(registry, "health"), "alpha") ==
          Health{80, 100});

    CodecRegistry future;
    (void)future.add<Health>(
        "health", Codec<Health>(9, [](const Health &) { return "future"; },
                                [](std::string_view) {
                                  return std::optional(Health{});
                                }));
    ProfileWriter ahead(
        future, {"save", {"health"}},
        snapshot::canonicalize(world.entities, world.identity_of()));
    CHECK(ahead.add<Health>("health", world.health, world.identity_of()).ok());
    const auto newer = ProfileSnapshot::decode(ahead.finish().encode());
    CHECK(newer.ok());
    CHECK(newer.value->extract<Health>(registry, "health").error ==
          Error::TooNew);
  }

  {
    struct LiveHealth : BaseComponent {
      int hp = 0, max_hp = 0;
    };
    EntityCollection coll;
    EntityHelper::ScopedCollection scope(coll);
    Entity &a = EntityHelper::createEntity();
    Entity &b = EntityHelper::createEntity();
    a.addComponent<LiveHealth>().hp = 80;
    a.get<LiveHealth>().max_hp = 100;
    b.addComponent<LiveHealth>().hp = 55;
    b.get<LiveHealth>().max_hp = 90;
    EntityHelper::merge_entity_arrays();
    std::unordered_map<EntityHandle, std::string> ids{
        {EntityHelper::handle_for(a), "alpha"},
        {EntityHelper::handle_for(b), "bravo"}};
    const auto identity_of = [&](const EntityHandle &h) { return ids.at(h); };

    ProfileWriter writer(
        registry, {"battle", {"health"}},
        snapshot::canonicalize(snapshot::take_entities(), identity_of));
    CHECK(writer
              .take<LiveHealth, Health>(
                  "health",
                  [](const LiveHealth &h) { return Health{h.hp, h.max_hp}; },
                  identity_of)
              .ok());
    const auto read = ProfileSnapshot::decode(writer.finish().encode());
    CHECK(read.ok());
    CHECK(at(read.value->extract<Health>(registry, "health"), "alpha") ==
          Health{80, 100});
    CHECK(at(read.value->extract<Health>(registry, "health"), "bravo") ==
          Health{55, 90});
  }

  printf("%d/%d checks passed\n", passed, run);
  if (passed != run) {
    printf("SOME TESTS FAILED!\n");
    return 1;
  }
  printf("ALL TESTS PASSED.\n");
  return 0;
}

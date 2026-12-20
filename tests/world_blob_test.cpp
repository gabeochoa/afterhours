#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/src/plugins/world_blob.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
namespace wb = afterhours::world_blob;

static int run = 0, passed = 0;
static void check(bool c, const char *e, int line) {
  run++;
  if (c)
    passed++;
  else
    std::fprintf(stderr, "  FAIL: %s (line %d)\n", e, line);
}
#define CHECK(e) check((e), #e, __LINE__)

namespace {

struct Pos : BaseComponent {
  float x = 0;
  float y = 0;
  std::int32_t room = 0;
  static bool serialize_blob(auto &a, Pos &self) {
    return a(self.x, self.y, self.room);
  }
};

struct HasName : BaseComponent {
  void update(std::string name) { name_value = std::move(name); }
  const std::string &name() const { return name_value; }
  static bool serialize_blob(auto &a, HasName &self) {
    return a(self.name_value, self.scores, self.nick);
  }
  std::vector<std::int32_t> scores;
  std::optional<std::string> nick;

private:
  std::string name_value;
};

enum class Kind : std::uint8_t { Wall, Customer, Drink };

struct Traits : BaseComponent {
  Kind kind = Kind::Wall;
  bool solid = false;
  std::array<std::int16_t, 3> offsets{};
  std::bitset<10> flags;
  std::pair<std::string, double> recipe;
  static bool serialize_blob(auto &a, Traits &self) {
    return a(self.kind, self.solid, self.offsets, self.flags, self.recipe);
  }
};

struct Holder : BaseComponent {
  EntityID held = -1;
  static bool serialize_blob(auto &a, Holder &self) { return a(self.held); }
};

struct Marker : BaseComponent {
  static bool serialize_blob(auto &, Marker &) { return true; }
};

// Stands in for a library component the game can't add a method to.
struct Foreign : BaseComponent {
  std::uint64_t stamp = 0;
};

struct RuntimeOnly : BaseComponent {
  void *cache = nullptr;
};

} // namespace

template <> struct wb::Codec<Foreign> {
  static bool serialize(auto &a, Foreign &self) { return a(self.stamp); }
};

namespace {

using Save = wb::World<std::tuple<Pos, HasName, Traits, Holder, Marker, Foreign>>;
using Bytes = std::vector<std::uint8_t>;
constexpr TagId WALL_TAG = 3;

static_assert(wb::BlobComponent<Pos>);
static_assert(wb::BlobComponent<Foreign>);
static_assert(!wb::BlobComponent<RuntimeOnly>);
static_assert(Save::CHECKSUM !=
              wb::World<std::tuple<HasName, Pos, Traits, Holder, Marker,
                                   Foreign>>::CHECKSUM);
static_assert(Save::CHECKSUM !=
              wb::World<std::tuple<Pos, HasName, Traits, Holder, Marker>>::
                  CHECKSUM);

wb::Options wall_options() {
  return {.is_static = [](const Entity &e) { return e.hasTag(WALL_TAG); }};
}

Entity *find(EntityCollection &c, EntityID id) {
  auto found = c.getEntityForID(id);
  return found ? found.value() : nullptr;
}

// The header is fixed at 21 bytes, so a test can rewrap an edited payload
// with a correct hash. A hash catches accidents, not a peer who means it,
// and the decoder has to refuse those too.
Bytes rewrap(const Bytes &payload, bool compressed = false) {
  Bytes blob = {'A', 'H', 'W', 'B'};
  wb::Writer writer;
  std::uint32_t version = 1;
  std::uint8_t flags = compressed ? 1 : 0;
  std::uint32_t raw = static_cast<std::uint32_t>(payload.size());
  std::uint64_t hash = core_hash(payload);
  writer(version, flags, raw, hash);
  blob.insert(blob.end(), writer.bytes.begin(), writer.bytes.end());
  const Bytes body = compressed ? compress_data(payload) : payload;
  blob.insert(blob.end(), body.begin(), body.end());
  return blob;
}

Bytes payload_of(const Bytes &blob) {
  Bytes body(blob.begin() + 21, blob.end());
  if ((blob[8] & 1) == 0)
    return body;
  auto inflated = decompress_data(body);
  return inflated ? *inflated : Bytes{};
}

void put32(Bytes &bytes, std::size_t at, std::uint32_t value) {
  for (int i = 0; i < 4; i++)
    bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
}

} // namespace

int main() {
  std::printf("Running world blob tests...\n\n");

  EntityCollection source;
  Entity &wall = source.createEntity();
  wall.entity_type = 99;
  wall.enableTag(WALL_TAG);
  auto &wall_pos = wall.addComponent<Pos>();
  wall_pos.x = 1.5f;
  wall_pos.y = -2.25f;
  wall_pos.room = 7;
  wall.addComponent<Marker>();
  Entity &customer = source.createEntity();
  auto &name = customer.addComponent<HasName>();
  name.update("Zoë ☕");
  name.scores = {3, -1, 4000};
  name.nick = "z";
  auto &traits = customer.addComponent<Traits>();
  traits.kind = Kind::Customer;
  traits.solid = true;
  traits.offsets = {-3, 0, 900};
  traits.flags.set(0);
  traits.flags.set(9);
  traits.recipe = {"latte", 2.5};
  customer.addComponent<Foreign>().stamp = 0xdeadbeefcafeull;
  customer.addComponent<RuntimeOnly>();
  Entity &item = source.createEntity();
  item.addComponent<Pos>().x = 4.f;
  customer.addComponent<Holder>().held = item.id;
  Entity &settings = source.createPermanentEntity();
  settings.addComponent<Marker>();
  source.merge_entity_arrays();
  Entity &dying = source.createEntity();
  dying.addComponent<Pos>();
  source.merge_entity_arrays();
  dying.cleanup = true;
  Entity &pending = source.createEntity(); // encode merges, so this travels
  pending.addComponent<HasName>().update("pending");
  const EntityID wall_id = wall.id, customer_id = customer.id, item_id = item.id;
  const EntityID settings_id = settings.id, pending_id = pending.id;

  auto blob = Save::encode(source);
  CHECK(blob.has_value());
  if (!blob)
    return 1;
  CHECK(blob->size() <= 21 + payload_of(*blob).size());

  EntityCollection target;
  Entity &junk = target.createEntity();
  junk.addComponent<Pos>().x = 123.f;
  target.merge_entity_arrays();
  const EntityHandle junk_handle = target.handle_for(junk);
  const EntityID junk_id = junk.id;
  auto result = Save::decode(target, *blob);
  CHECK(result.ok());
  CHECK(result.entities == 5);
  CHECK(target.get_entities().size() == 5);
  CHECK(find(target, junk_id) == nullptr);
  CHECK(!target.resolve(junk_handle)); // no handle survives a restore

  Entity *got_wall = find(target, wall_id);
  CHECK(got_wall && got_wall->entity_type == 99 && got_wall->hasTag(WALL_TAG));
  CHECK(got_wall && got_wall->get<Pos>().x == 1.5f &&
        got_wall->get<Pos>().y == -2.25f && got_wall->get<Pos>().room == 7);
  CHECK(got_wall && got_wall->has<Marker>() && !got_wall->has<HasName>());
  CHECK(got_wall && target.resolve(target.handle_for(*got_wall)));
  Entity *got_customer = find(target, customer_id);
  CHECK(got_customer && got_customer->get<HasName>().name() == "Zoë ☕");
  CHECK(got_customer &&
        got_customer->get<HasName>().scores ==
            std::vector<std::int32_t>({3, -1, 4000}));
  CHECK(got_customer && got_customer->get<HasName>().nick == std::optional<std::string>("z"));
  CHECK(got_customer && got_customer->get<Traits>().kind == Kind::Customer);
  CHECK(got_customer && got_customer->get<Traits>().offsets[2] == 900);
  CHECK(got_customer && got_customer->get<Traits>().flags.test(9) &&
        got_customer->get<Traits>().recipe.first == "latte" &&
        got_customer->get<Traits>().recipe.second == 2.5);
  CHECK(got_customer && got_customer->get<Foreign>().stamp == 0xdeadbeefcafeull);
  CHECK(got_customer && !got_customer->has<RuntimeOnly>());
  CHECK(got_customer && find(target, got_customer->get<Holder>().held) &&
        got_customer->get<Holder>().held == item_id);
  CHECK(find(target, settings_id) && target.is_permanent(settings_id));
  CHECK(find(target, pending_id) &&
        find(target, pending_id)->get<HasName>().name() == "pending");
  CHECK(Save::encode(target) == blob); // a round trip, not an approximation

  // Incompressible payloads go out raw, and a compressed one reads back
  // whether or not this build's compressor would have chosen it.
  EntityCollection noisy;
  std::string noise;
  std::uint32_t r = 4242;
  for (int i = 0; i < 5000; i++) {
    r = r * 1664525u + 1013904223u;
    noise.push_back(static_cast<char>(r >> 24));
  }
  noisy.createEntity().addComponent<HasName>().update(noise);
  auto noisy_blob = Save::encode(noisy);
  CHECK(noisy_blob && ((*noisy_blob)[8] & 1) == 0);
  EntityCollection inflated;
  CHECK(Save::decode(inflated, rewrap(payload_of(*blob), true)).ok());
  CHECK(Save::encode(inflated) == blob);

  // Dynamic-only keeps the client's walls exactly as they were.
  EntityCollection client;
  CHECK(Save::decode(client, *blob).ok());
  find(client, wall_id)->get<Pos>().x = 999.f;
  Entity &local = client.createEntity();
  local.addComponent<Pos>().x = 5.f;
  client.merge_entity_arrays();
  const EntityID local_id = local.id;
  find(source, customer_id)->get<HasName>().update("moved on");
  auto sync = Save::encode_dynamic_only(source, wall_options());
  CHECK(sync.has_value());
  CHECK(!Save::encode_dynamic_only(source)); // no predicate, no guess
  auto synced = Save::decode(client, *sync, wall_options());
  CHECK(synced.ok() && synced.dynamic_only);
  CHECK(find(client, wall_id) && find(client, wall_id)->get<Pos>().x == 999.f);
  CHECK(find(client, customer_id) &&
        find(client, customer_id)->get<HasName>().name() == "moved on");
  CHECK(find(client, local_id) == nullptr);
  CHECK(client.is_permanent(settings_id));

  // Every refusal leaves the live world byte for byte as it was.
  const auto before = Save::encode(client);
  auto untouched = [&] { return Save::encode(client) == before; };
  auto refused = [&](const Bytes &bad, const wb::Options &options = {}) {
    auto outcome = Save::decode(client, bad, options);
    return !outcome.ok() && !outcome.message.empty() && untouched();
  };
  Bytes flipped = *blob;
  flipped.back() ^= 0xff;
  CHECK(refused(flipped));
  CHECK(refused({blob->begin(), blob->end() - 3}));
  Bytes trailing = *blob;
  trailing.push_back(0);
  CHECK(refused(trailing));
  CHECK(refused(Bytes{'n', 'o', 'p', 'e'}));
  CHECK(refused(*sync)); // dynamic blob, nowhere to put the walls
  CHECK(Save::decode(client, *sync).error ==
        wb::DecodeError::MissingStaticPredicate);
  CHECK(untouched());
  wb::Options capped;
  capped.max_payload_bytes = 32;
  CHECK(Save::decode(client, *blob, capped).error == wb::DecodeError::TooLarge);
  CHECK(untouched());
  CHECK(refused(rewrap(payload_of(*blob), true), capped));
  wb::Options wrong_schema;
  wrong_schema.schema_version = 2;
  CHECK(Save::decode(client, *blob, wrong_schema).error ==
        wb::DecodeError::SchemaMismatch);
  CHECK(untouched());

  // A reordered tuple, and crafted payloads with a correct hash.
  using Reordered =
      wb::World<std::tuple<HasName, Pos, Traits, Holder, Marker, Foreign>>;
  CHECK(Reordered::decode(client, *blob).error ==
        wb::DecodeError::SchemaMismatch);
  CHECK(untouched());
  const Bytes good = payload_of(*blob);
  Bytes duplicate = good; // second entity takes the first entity's id
  put32(duplicate, 21 + 41 + 4, static_cast<std::uint32_t>(wall_id));
  CHECK(refused(rewrap(duplicate)));
  Bytes wild_id = good;
  put32(wild_id, 21 + 4, 2000000000u);
  CHECK(refused(rewrap(wild_id)));
  Bytes huge_count = good;
  put32(huge_count, 17, 4000000000u);
  CHECK(refused(rewrap(huge_count)));
  Bytes future_entity = good;
  put32(future_entity, 21, 99);
  CHECK(Save::decode(client, rewrap(future_entity)).error ==
        wb::DecodeError::VersionMismatch);
  CHECK(untouched());
  Bytes bad_mask = good; // first entity grows a component nobody declared
  bad_mask[21 + 21] |= 0x40;
  CHECK(refused(rewrap(bad_mask)));
  Bytes leftover = good;
  leftover.push_back(7);
  CHECK(refused(rewrap(leftover)));
  Bytes future = *blob;
  put32(future, 4, 99);
  CHECK(Save::decode(client, future).error ==
        wb::DecodeError::VersionMismatch);
  CHECK(untouched());

  // A preserved wall and a decoded entity can't share an id. The wall
  // loses its tag on the server, so the next sync carries it as dynamic.
  EntityCollection split;
  CHECK(Save::decode(split, *blob).ok());
  EntityCollection server;
  CHECK(Save::decode(server, *blob).ok());
  find(server, wall_id)->disableTag(WALL_TAG);
  auto clashed = Save::encode_dynamic_only(server, wall_options());
  const auto split_before = Save::encode(split);
  CHECK(clashed && !Save::decode(split, *clashed, wall_options()).ok());
  CHECK(Save::encode(split) == split_before);

  // Fixups run once ids resolve again, which is what makes a dangling
  // held item and a cleared singleton registration repairable.
  EntityCollection dangling;
  CHECK(Save::decode(dangling, *blob).ok());
  find(dangling, customer_id)->get<Holder>().held = 424242;
  dangling.registerSingleton<Marker>(*find(dangling, settings_id));
  auto broken = Save::encode(dangling);
  wb::Options repairing;
  repairing.fixup = [](EntityCollection &c) {
    for (const auto &sp : c.get_entities())
      if (sp && sp->has<Holder>() && !c.getEntityForID(sp->get<Holder>().held))
        sp->get<Holder>().held = -1;
  };
  CHECK(Save::decode(dangling, *broken, repairing).ok());
  CHECK(find(dangling, customer_id)->get<Holder>().held == -1);
  CHECK(!dangling.has_singleton<Marker>());

  // Restored ids are claimed, so new entities don't recycle a live one.
  EntityCollection claimed_source;
  Entity &only = claimed_source.createEntity();
  only.addComponent<Pos>();
  claimed_source.merge_entity_arrays();
  const EntityID claimed_id = only.id;
  auto claimed_blob = Save::encode(claimed_source);
  only.cleanup = true;
  claimed_source.cleanup(); // the id goes back on the free list here
  EntityCollection claimed;
  CHECK(Save::decode(claimed, *claimed_blob).ok());
  Entity &fresh = claimed.createEntity();
  CHECK(fresh.id != claimed_id);
  CHECK(find(claimed, claimed_id) != nullptr);

  // A peer whose ids ran ahead of this process gets the same treatment.
  EntityCollection ahead_source;
  Entity &ahead = ahead_source.createEntity();
  ahead.addComponent<Pos>();
  ahead_source.merge_entity_arrays();
  ahead.id = 100000;
  auto ahead_blob = Save::encode(ahead_source);
  EntityCollection ahead_target;
  CHECK(Save::decode(ahead_target, *ahead_blob).ok());
  CHECK(ahead_target.createEntity().id > 100000);

  std::printf("\n%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

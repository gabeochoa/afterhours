#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/level.h>

#include <cstdio>
#include <stdexcept>
#include <string>

using namespace afterhours;

static int checks = 0, failures = 0;
static void check(bool c, const std::string &w) {
  ++checks;
  if (!c) { ++failures; std::printf("  FAIL: %s\n", w.c_str()); }
}

struct Pos : BaseComponent { float x = 0, y = 0; Pos() = default; Pos(float a, float b) : x(a), y(b) {} };
struct Label : BaseComponent { std::string text; int hp = 0; Label() = default; Label(std::string t, int h) : text(std::move(t)), hp(h) {} };

static level::Registry make_registry() {
  level::Registry reg;
  reg.register_type("crate",
      [](Entity &e, const level::Json &r) { e.addComponent<Pos>(r.value<float>("x", 0.f), r.value<float>("y", 0.f)); },
      [](const Entity &e, level::Json &out) { out["x"] = e.get<Pos>().x; out["y"] = e.get<Pos>().y; });
  reg.register_type("sign",
      [](Entity &e, const level::Json &r) {
        e.addComponent<Pos>(r.value<float>("x", 0.f), r.value<float>("y", 0.f));
        e.addComponent<Label>(r.value<std::string>("text", ""), r.value<int>("hp", 0));
      },
      [](const Entity &e, level::Json &out) {
        out["x"] = e.get<Pos>().x; out["y"] = e.get<Pos>().y;
        out["text"] = e.get<Label>().text; out["hp"] = e.get<Label>().hp;
      });
  return reg;
}

static Entity *resolve(const EntityCollection &coll, const level::LoadedLevel &lvl, std::size_t i) {
  OptEntity e = coll.resolve(lvl.entries[i].handle);
  return e ? e.value() : nullptr;
}

int main() {
  level::Registry reg = make_registry();
  check(reg.size() == 2 && reg.has("crate") && !reg.has("ghost"), "registry holds two types");
  check(!reg.register_type("crate", [](Entity &, const level::Json &) {}, {}), "duplicate type rejected");
  check(!reg.register_type("", [](Entity &, const level::Json &) {}, {}), "empty type rejected");

  EntityCollection coll;
  auto records = level::Json::parse(R"([
    {"type": "crate", "x": 1.5, "y": 2.5},
    {"type": "sign", "x": 3.0, "text": "hi", "hp": 7},
    {"type": "ghost", "x": 9.0},
    {"x": 1.0},
    {"type": 42},
    7
  ])");
  auto loaded = reg.load(coll, records);
  check(!loaded.ok(), "bad records make load report errors");
  check(loaded.errors.size() == 4, "unknown, missing, non-string and non-object records all error");
  check(loaded.errors[0].kind == level::ErrorKind::UnknownType &&
        loaded.errors[0].type == "ghost" && loaded.errors[0].index == 2, "unknown type is a typed error, no crash");
  check(loaded.errors[1].kind == level::ErrorKind::MalformedRecord && loaded.errors[1].index == 3, "missing type is malformed, skipped");
  check(loaded.errors[2].kind == level::ErrorKind::MalformedRecord && loaded.errors[2].index == 4, "non-string type is malformed, skipped");
  check(loaded.errors[3].kind == level::ErrorKind::MalformedRecord && loaded.errors[3].index == 5, "non-object record is malformed, skipped");
  check(loaded.level.size() == 2, "known records still load");
  check(loaded.level.entries[0].handle.valid() && loaded.level.entries[0].type == "crate", "entries hold a valid handle and type, no raw pointer");
  Entity *c = resolve(coll, loaded.level, 0);
  Entity *s = resolve(coll, loaded.level, 1);
  check(c && c->has<Pos>() && c->get<Pos>().x == 1.5f && c->get<Pos>().y == 2.5f, "crate components from JSON");
  check(s && s->has<Pos>() && s->has<Label>() && s->get<Label>().text == "hi" && s->get<Label>().hp == 7, "sign components from JSON");

  EntityCollection coll_bad;
  auto not_array = reg.load(coll_bad, level::Json::parse(R"({"type": "crate", "x": 1.0})"));
  check(not_array.level.empty() && not_array.errors.size() == 1 &&
        not_array.errors[0].kind == level::ErrorKind::MalformedRecord, "non-array records rejected as one error");

  // Wrong-typed field: a JsonError from the field read, still InvalidField.
  level::Registry fragile_reg;
  fragile_reg.register_type("fragile",
      [](Entity &e, const level::Json &r) { e.addComponent<Pos>(r.value<float>("x", 0.f), 0.f); }, {});
  EntityCollection coll_fragile;
  auto bad_field = fragile_reg.load(coll_fragile, level::Json::parse(R"([{"type": "fragile", "x": "wide"}])"));
  check(bad_field.level.empty() && bad_field.errors.size() == 1 &&
        bad_field.errors[0].kind == level::ErrorKind::InvalidField, "wrong-typed field surfaces as typed error, no throw");
  coll_fragile.cleanup();
  check(coll_fragile.get_entities().empty(), "failed construct leaves no live entity");

  // Non-Json throws from construct: caught at the boundary, half-built
  // entity marked for cleanup (visible until the sweep), no entry kept.
  level::Registry throwing_reg;
  Entity *half_built = nullptr;
  throwing_reg.register_type("boom",
      [&half_built](Entity &e, const level::Json &) {
        e.addComponent<Pos>(1.f, 2.f);
        half_built = &e;
        throw std::runtime_error("construct exploded");
      }, {});
  throwing_reg.register_type("thunk",
      [](Entity &, const level::Json &) { throw 42; }, {});
  EntityCollection coll_throw;
  auto threw = throwing_reg.load(coll_throw, level::Json::parse(R"([{"type": "boom"}, {"type": "thunk"}])"));
  check(threw.level.empty() && threw.errors.size() == 2, "throwing constructs keep no entries, load does not throw");
  check(threw.errors[0].kind == level::ErrorKind::ConstructFailed &&
        threw.errors[1].kind == level::ErrorKind::ConstructFailed, "std::exception and non-std throws are ConstructFailed");
  const EntityHandle half_handle = half_built ? coll_throw.handle_for(*half_built) : EntityHandle::invalid();
  check(half_built && half_built->cleanup && half_built->has<Pos>() &&
        coll_throw.resolve(half_handle), "half-built entity stays resolvable, marked cleanup, until the sweep");
  coll_throw.cleanup();
  check(!coll_throw.resolve(half_handle), "cleanup sweep drops the half-built entity (handle stale)");
  check(coll_throw.get_entities().empty(), "cleanup sweep removes the half-built entities");

  c->get<Pos>().x = 10.f;
  s->get<Label>().text = "bye";
  auto out = reg.write_back(coll, loaded.level);
  check(out.ok() && out.records.is_array() && out.records.size() == 2, "write-back emits a JSON array");
  check(out.records[0].value<std::string>("type", "") == "crate" && out.records[0].value<float>("x", 0.f) == 10.f, "writer need not stamp type; mutated crate round-trips");
  check(out.records[1].value<std::string>("type", "") == "sign" && out.records[1].value<std::string>("text", "") == "bye" &&
        out.records[1].value<int>("hp", 0) == 7, "mutated sign round-trips");

  EntityCollection coll2;
  auto reparsed = level::Json::parse(out.records.dump());
  auto reloaded = reg.load(coll2, reparsed);
  Entity *rc = reloaded.level.empty() ? nullptr : resolve(coll2, reloaded.level, 0);
  check(reloaded.ok() && reloaded.level.size() == 2 && rc && rc->get<Pos>().x == 10.f, "dumped records parse and reload identically");

  // A writer stamping its own registered type is fine; spoofing another
  // type (or a non-string) is rejected and no record is emitted.
  level::Registry spoof_reg;
  spoof_reg.register_type("honest",
      [](Entity &e, const level::Json &) { e.addComponent<Pos>(1.f, 1.f); },
      [](const Entity &e, level::Json &o) { o["type"] = "honest"; o["x"] = e.get<Pos>().x; });
  spoof_reg.register_type("liar",
      [](Entity &e, const level::Json &) { e.addComponent<Pos>(2.f, 2.f); },
      [](const Entity &, level::Json &o) { o["type"] = "honest"; o["x"] = 2.f; });
  spoof_reg.register_type("mute",
      [](Entity &e, const level::Json &) { e.addComponent<Pos>(3.f, 3.f); },
      [](const Entity &, level::Json &o) { o["type"] = 7; });
  EntityCollection coll_spoof;
  auto spoofed = spoof_reg.load(coll_spoof, level::Json::parse(R"([{"type": "honest"}, {"type": "liar"}, {"type": "mute"}])"));
  auto spoof_out = spoof_reg.write_back(coll_spoof, spoofed.level);
  check(spoof_out.records.size() == 1 && spoof_out.records[0].value<std::string>("type", "") == "honest",
        "honest type stamp accepted, spoofed records withheld");
  check(spoof_out.errors.size() == 2 &&
        spoof_out.errors[0].kind == level::ErrorKind::TypeMismatch && spoof_out.errors[0].type == "liar" &&
        spoof_out.errors[1].kind == level::ErrorKind::TypeMismatch && spoof_out.errors[1].type == "mute",
        "type spoof and non-string type are TypeMismatch errors");
  EntityCollection coll_spoof2;
  auto spoof_reload = spoof_reg.load(coll_spoof2, level::Json::parse(spoof_out.records.dump()));
  check(spoof_reload.ok() && spoof_reload.level.size() == 1, "surviving records reload without UnknownType");

  // NoWriter: registered without a write function.
  EntityCollection coll_nowrite;
  auto nowrite = fragile_reg.load(coll_nowrite, level::Json::parse(R"([{"type": "fragile", "x": 5.0}])"));
  auto nowrite_out = fragile_reg.write_back(coll_nowrite, nowrite.level);
  check(nowrite_out.records.empty() && nowrite_out.errors.size() == 1 &&
        nowrite_out.errors[0].kind == level::ErrorKind::NoWriter, "missing writer is a NoWriter error, no record");

  // Throwing writers: Json and non-Json failures are typed, other entries
  // still write, and write_back itself never throws.
  level::Registry write_throw_reg;
  write_throw_reg.register_type("good",
      [](Entity &e, const level::Json &) { e.addComponent<Pos>(1.f, 0.f); },
      [](const Entity &e, level::Json &o) { o["x"] = e.get<Pos>().x; });
  write_throw_reg.register_type("explodes",
      [](Entity &e, const level::Json &) { e.addComponent<Pos>(2.f, 0.f); },
      [](const Entity &, level::Json &) { throw std::runtime_error("write exploded"); });
  write_throw_reg.register_type("badjson",
      [](Entity &e, const level::Json &) { e.addComponent<Pos>(3.f, 0.f); },
      [](const Entity &, level::Json &) { (void)level::Json("wide").get<float>(); });
  write_throw_reg.register_type("thunks",
      [](Entity &e, const level::Json &) { e.addComponent<Pos>(4.f, 0.f); },
      [](const Entity &, level::Json &) { throw 7; });
  EntityCollection coll_wthrow;
  auto wthrow = write_throw_reg.load(coll_wthrow,
      level::Json::parse(R"([{"type": "good"}, {"type": "explodes"}, {"type": "badjson"}, {"type": "thunks"}])"));
  auto wthrow_out = write_throw_reg.write_back(coll_wthrow, wthrow.level);
  check(wthrow_out.records.size() == 1 && wthrow_out.errors.size() == 3, "throwing writers are skipped, good entry still writes");
  check(wthrow_out.errors[0].kind == level::ErrorKind::WriteFailed &&
        wthrow_out.errors[1].kind == level::ErrorKind::InvalidField &&
        wthrow_out.errors[2].kind == level::ErrorKind::WriteFailed,
        "runtime_error and int writes are WriteFailed, JsonError write is InvalidField");

  // Stale/dead entities: swept, then the slot/id is recycled by a new
  // entity. write_back must report StaleEntity, never read the newcomer;
  // unload must not mark the newcomer for cleanup.
  level::Registry stale_reg = make_registry();
  EntityCollection coll_stale;
  auto stale = stale_reg.load(coll_stale, level::Json::parse(R"([{"type": "crate", "x": 1.0, "y": 1.0}])"));
  Entity *doomed = resolve(coll_stale, stale.level, 0);
  check(doomed != nullptr, "stale-test entity resolves while alive");
  coll_stale.markIDForCleanup(doomed->id);
  auto presweep = stale_reg.write_back(coll_stale, stale.level);
  check(presweep.ok() && presweep.records.empty(), "cleanup-marked but unswept entity is omitted silently");
  coll_stale.cleanup();
  Entity &recycled = coll_stale.createEntity();
  recycled.addComponent<Pos>(99.f, 99.f);
  check(coll_stale.resolve(stale.level.entries[0].handle).valid() == false, "handle is stale after sweep and recycle");
  auto stale_out = stale_reg.write_back(coll_stale, stale.level);
  check(stale_out.records.empty() && stale_out.errors.size() == 1 &&
        stale_out.errors[0].kind == level::ErrorKind::StaleEntity, "dead entity write-back is StaleEntity, newcomer never read");
  level::Registry::unload(coll_stale, stale.level);
  check(stale.level.empty() && !recycled.cleanup, "unload skips the stale entry and does not mark the recycled entity");
  coll_stale.cleanup();
  coll_stale.merge_entity_arrays();
  check(coll_stale.get_entities().size() == 1 && coll_stale.get_entities()[0]->get<Pos>().x == 99.f, "recycled entity survives stale unload");

  level::Registry::unload(coll, loaded.level);
  check(loaded.level.empty(), "unload clears the loaded list");
  coll.cleanup();
  check(coll.get_entities().empty(), "unloaded entities are cleaned up");

  std::printf("level_test: %d/%d checks passed\n", checks - failures, checks);
  return failures > 0 ? 1 : 0;
}

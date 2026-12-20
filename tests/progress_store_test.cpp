#include <afterhours/src/plugins/progress_store.h>

#include <array>
#include <bitset>
#include <cstdio>
#include <string>

using namespace afterhours::saves;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    failures++;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}

// rockbottom src/game.h:9-61 as of 2026-12-19: a 1,000-stone pile
// (stage_count(0) in src/site.h:30), 21 badges, and the Ledger below.
// The stable badge ids are src/save.h:69-91, which that game wrote for
// itself after gaps.md was drafted. gaps.md says fourteen badges and no
// save at all; the game moved, and this fixture uses what it has now.
constexpr std::array<std::string_view, 21> BADGES = {
    "splash", "upgrade", "shelf",   "no-bounce", "five",     "exact",
    "fifty-one", "sixty-five", "eighty-eight", "eighty-nine", "long",
    "longer", "level",   "echo",    "century",   "salvage",  "passenger",
    "collector", "by-hand", "no-skip", "secret"};
struct Ledger {
  int left = 1000, finish = 0;
  std::int64_t cents = 0, last_pay = 0;
  int best = 0, best_cm = 0, previous_skips = 0, previous_cm = 0;
  std::bitset<21> badges;
  bool practice = false;
  bool operator==(const Ledger &) const = default;
};

// The whole adoption: name the fields. No format, checksum, or file code.
ProgressStore store_of(const Ledger &l) {
  ProgressStore store;
  store.set_counter("ledger.left", l.left);
  store.set_counter("ledger.finish", l.finish);
  store.set_counter("ledger.cents", l.cents);
  store.set_counter("ledger.last_pay", l.last_pay);
  store.set_counter("ledger.previous_skips", l.previous_skips);
  store.set_counter("ledger.previous_cm", l.previous_cm);
  store.record_best("ledger.best", l.best);
  store.record_best("ledger.best_cm", l.best_cm);
  store.set_flag("ledger.practice", l.practice);
  for (std::size_t i = 0; i < BADGES.size(); i++)
    if (l.badges.test(i))
      store.earn_badge(BADGES[i]);
  return store;
}
Ledger ledger_of(const ProgressStore &store) {
  Ledger l;
  l.left = static_cast<int>(store.counter("ledger.left", 1000));
  l.finish = static_cast<int>(store.counter("ledger.finish"));
  l.cents = store.counter("ledger.cents");
  l.last_pay = store.counter("ledger.last_pay");
  l.previous_skips = static_cast<int>(store.counter("ledger.previous_skips"));
  l.previous_cm = static_cast<int>(store.counter("ledger.previous_cm"));
  l.best = static_cast<int>(store.best("ledger.best").value_or(0));
  l.best_cm = static_cast<int>(store.best("ledger.best_cm").value_or(0));
  l.practice = store.flag("ledger.practice");
  for (std::size_t i = 0; i < BADGES.size(); i++)
    l.badges.set(i, store.has_badge(BADGES[i]));
  return l;
}
} // namespace

int main() {
  Ledger want;
  want.left = 137;
  want.finish = 3;
  want.cents = 1234567890123LL;
  want.last_pay = 8800;
  want.best = 89;
  want.best_cm = 12180;
  want.previous_skips = 51;
  want.previous_cm = 5250;
  want.practice = true;
  for (int i : {0, 1, 2, 6, 9, 10, 13, 18, 20})
    want.badges.set(static_cast<std::size_t>(i));

  const std::string exported = store_of(want).encode(1797724200);
  const auto got = ProgressStore::decode("  " + exported + "\n");
  check(got.ok() && got.written_at == 1797724200,
        "rockbottom export decodes with its stamp");
  check(got.store && ledger_of(*got.store) == want,
        "rockbottom badges, bests, and pile round-trip exactly");
  check(got.store && got.store->encode(1797724200) == exported,
        "re-encoding is byte-identical");
  check(ledger_of(ProgressStore{}) == Ledger{},
        "an empty store gives the fresh pile, not zero stones");

  std::string flipped = exported;
  const std::size_t at = flipped.rfind(' ') + 10;
  flipped[at] = flipped[at] == 'A' ? 'B' : 'A';
  check(ProgressStore::decode(flipped).status ==
            EnvelopeStatus::BadChecksum,
        "a flipped payload byte is a bad checksum");
  std::string restamped = exported;
  restamped.replace(restamped.find("1797724200"), 10, "1797724201");
  check(ProgressStore::decode(restamped).status ==
            EnvelopeStatus::BadChecksum,
        "the checksum covers the written-at stamp");
  for (const std::string &bad :
       {std::string{}, std::string("hello"), exported.substr(0, exported.size() - 7),
        "other-save/1" + exported.substr(exported.find(' ')),
        encode_envelope("not progress", 7),
        encode_envelope("afterhours-progress/1\ncounter a 1\ncounter a 2\n", 7),
        encode_envelope("afterhours-progress/1\nflag a 2\n", 7),
        encode_envelope("afterhours-progress/1\nbadge a 1\n", 7),
        encode_envelope("afterhours-progress/1\nmystery a 1\n", 7),
        encode_envelope("afterhours-progress/1\ncounter a 1x\n", 7),
        encode_envelope("afterhours-progress/1\ncounter a 1", 7)})
    check(!ProgressStore::decode(bad).ok() && !ProgressStore::decode(bad).store,
          "corrupt, truncated, and wrong-magic inputs are refused whole");
  std::string newer = exported;
  newer.replace(0, std::string("afterhours-save/1").size(), "afterhours-save/2");
  check(ProgressStore::decode(newer).status ==
            EnvelopeStatus::UnsupportedVersion,
        "a newer envelope isn't called corrupt");

  ProgressStore store;
  check(store.record_best("score", 10) && !store.record_best("score", 10) &&
            !store.record_best("score", 9) && store.record_best("score", 11),
        "a higher best only improves");
  check(store.record_best("lap_ms", 900, BestDirection::Lower) &&
            !store.record_best("lap_ms", 901, BestDirection::Lower) &&
            store.record_best("lap_ms", 850, BestDirection::Lower) &&
            store.best("lap_ms") == 850,
        "a lower best only improves");
  check(!store.record_best("score", 1, BestDirection::Lower) &&
            store.best("score") == 11,
        "a best can't change direction");
  check(store.earn_badge("first") && !store.earn_badge("first"),
        "a badge reports only the first earn");
  check(store.unlock("hard") && !store.unlock("hard") && store.unlocked("hard"),
        "an unlock reports only the first time");
  check(!store.set_counter("first", 3) && !store.set_flag("bad key", true) &&
            !store.set_flag("", true) && !store.best("first"),
        "a key keeps one kind and bad keys refuse");
  check(store.add_counter("runs") == 1 && store.add_counter("runs", 4) == 5 &&
            !store.add_counter("first"),
        "counters add and refuse other kinds");
  store.set_counter("huge", std::numeric_limits<std::int64_t>::max());
  check(store.add_counter("huge", 5) ==
            std::numeric_limits<std::int64_t>::max(),
        "a counter saturates instead of wrapping");
  const auto kinds = ProgressStore::decode(store.encode(0));
  check(kinds.store && *kinds.store == store, "every kind round-trips");

  check(base64_encode("") == "" && base64_encode("f") == "Zg==" &&
            base64_encode("fo") == "Zm8=" && base64_encode("foo") == "Zm9v",
        "base64 spellings");
  check(base64_decode(" Zm\n9v ") == "foo" && !base64_decode("Zm9") &&
            !base64_decode("Zh==") && !base64_decode("Zm9v=AAA") &&
            !base64_decode("Zm*v"),
        "base64 rejects bad length, padding bits, and alphabet");
  const std::string binary("a\0b\xff\n", 5);
  const auto envelope = decode_envelope(encode_envelope(binary, 42));
  check(envelope.ok() && envelope.envelope->payload == binary &&
            envelope.envelope->written_at == 42,
        "a binary payload survives the envelope");
  check(decode_envelope(encode_envelope("", 0)).envelope->payload.empty(),
        "an empty payload survives");

  check(clamped_elapsed_seconds(100, 160, 3600) == 60, "elapsed in range");
  check(clamped_elapsed_seconds(100, 100, 3600) == 0 &&
            clamped_elapsed_seconds(100, 99, 3600) == 0 &&
            clamped_elapsed_seconds(0, 99999, 3600) == 0 &&
            clamped_elapsed_seconds(100, 160, 0) == 0,
        "elapsed floors at zero");
  check(clamped_elapsed_seconds(100, 3700, 3600) == 3600 &&
            clamped_elapsed_seconds(100, 100 + 30 * 86400, 3600) == 3600 &&
            clamped_elapsed_seconds(1, std::numeric_limits<std::int64_t>::max(),
                                    3600) == 3600,
        "elapsed caps without overflowing");

  std::string local = "previous save";
  std::string order;
  auto decode_progress = [&order](const Envelope &e) {
    order += "d";
    return ProgressStore::decode(e).ok();
  };
  auto write_local = [&](const Envelope &e) {
    order += "w";
    local = encode_envelope(e.payload, e.written_at);
    return true;
  };
  check(restore_envelope(flipped, decode_progress, write_local) ==
                RestoreStatus::BadChecksum &&
            order.empty() && local == "previous save",
        "a bad checksum never reaches decode or the local save");
  check(restore_envelope(encode_envelope("junk", 1), decode_progress,
                         write_local) == RestoreStatus::DecodeFailed &&
            order == "d" && local == "previous save",
        "a payload the game refuses leaves the local save alone");
  order.clear();
  check(restore_envelope(exported, decode_progress, write_local) ==
                RestoreStatus::Ok &&
            order == "dw" && local == exported,
        "local is written once, after a successful decode");
  check(restore_envelope(exported, decode_progress,
                         [](const Envelope &) { return false; }) ==
            RestoreStatus::WriteFailed,
        "a failed local write is reported");

  if (failures == 0)
    std::printf("progress_store_test: all passed\n");
  return failures ? 1 : 0;
}

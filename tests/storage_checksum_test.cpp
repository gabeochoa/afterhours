#include <afterhours/src/plugins/storage_codec.h>

#include <cstdio>
#include <optional>
#include <string>
#include <vector>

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

// Flip one character to something else of the same kind, so the envelope
// still has the right shape and only the checksum can catch it.
static std::string flip(std::string text, std::size_t at) {
  char &c = text[at];
  c = c == '0' ? '1' : (c >= '1' && c <= '9' ? '0' : (c == 'a' ? 'b' : 'a'));
  return text;
}

int main() {
  const auto strings = make_string_codec(2);

  // The exact bytes are part of the format, so they're pinned rather than
  // recomputed from the code that produces them. 5a40... is FNV-1a 64 over
  // "afterhours-storage-codec/2\n2\nhello".
  CHECK(strings.encode("hello") ==
        "afterhours-storage-codec/2\n2\n5a4018c700ccec74\nhello");
  CHECK(make_string_codec(1).encode("base") ==
        "afterhours-storage-codec/2\n1\n5c19ff5b5bed5ee6\nbase");

  const std::string good = strings.encode("volume=7;brightness=42");
  {
    const auto read = strings.decode(good);
    CHECK(read.status == DecodeStatus::Ok);
    CHECK(read.value == "volume=7;brightness=42");
    CHECK(read.envelope_version == 2 && read.checksum_verified);
    CHECK(read.found_version == 2);
    CHECK(peek_version(good) == 2);
  }

  const std::size_t checksum_at = good.find('\n', good.find('\n') + 1) + 1;
  const std::size_t payload_at = good.find('\n', checksum_at) + 1;
  // Payload, checksum, payload version, magic. The version matters most:
  // without it in the sum, damage there would pick the migrations.
  for (const std::size_t at :
       {payload_at, good.size() - 1, checksum_at, checksum_at + 15,
        checksum_at - 2, std::size_t{3}}) {
    const auto read = strings.decode(flip(good, at));
    CHECK(read.status == DecodeStatus::Corrupt && !read.value);
    CHECK(!read.checksum_verified);
  }
  CHECK(strings.decode(flip(good, payload_at)).message ==
        "envelope checksum doesn't match");
  CHECK(!peek_version(flip(good, payload_at)).has_value());

  // Truncation at every seam, plus trailing damage a length check would miss.
  for (const std::string &cut :
       {good.substr(0, good.size() - 1), good.substr(0, payload_at),
        good.substr(0, payload_at - 1), good.substr(0, checksum_at + 8),
        good.substr(0, checksum_at - 1), good.substr(0, 10), good + "x",
        std::string{}, std::string("afterhours-storage-codec/2"),
        std::string("afterhours-storage-codec/2\n2\nnot-hex-at-all!!\nhello"),
        std::string("afterhours-storage-codec/2\n2\n5a40\nhello"),
        std::string("afterhours-storage-codec/x\n2\nhello"),
        std::string("afterhours-storage-codec/0\n2\nhello")}) {
    const auto read = strings.decode(cut);
    CHECK(read.status == DecodeStatus::Corrupt && !read.value);
  }

  {
    // A damaged version line reports corruption, not a save from the future.
    std::string damaged = good;
    damaged[checksum_at - 2] = '9';
    CHECK(strings.decode(damaged).status == DecodeStatus::Corrupt);
    // A genuinely newer payload still says so, with its checksum intact.
    const auto newer = strings.decode(make_string_codec(9).encode("hello"));
    CHECK(newer.status == DecodeStatus::TooNew);
    CHECK(newer.found_version == 9 && newer.checksum_verified);
    // And so does an envelope this library predates.
    const auto envelope =
        strings.decode("afterhours-storage-codec/3\nwhatever it invented");
    CHECK(envelope.status == DecodeStatus::TooNew);
    CHECK(envelope.envelope_version == 3 && !envelope.value);
  }

  {
    // Envelope 1, built by hand the way the old encoder wrote it. It reads,
    // and the result says plainly that nothing verified it.
    const auto old = strings.decode("afterhours-storage-codec/1\n2\nvolume=7");
    CHECK(old.status == DecodeStatus::Ok && old.value == "volume=7");
    CHECK(old.envelope_version == 1 && !old.checksum_verified);
    CHECK(peek_version("afterhours-storage-codec/1\n2\nvolume=7") == 2);
    // Its third line starting with hex doesn't confuse anyone, because the
    // magic is what tells the envelopes apart.
    const auto hexish =
        strings.decode("afterhours-storage-codec/1\n2\n5a4018c700ccec74\nx");
    CHECK(hexish.value == "5a4018c700ccec74\nx");
    // Re-encoding an old save upgrades it without the game asking.
    const auto rewritten = strings.decode(strings.encode(*old.value));
    CHECK(rewritten.envelope_version == 2 && rewritten.checksum_verified);
  }

  {
    int migrations = 0;
    const Codec<std::string> current(
        3, [](const std::string &v) { return v; },
        [](std::string_view v) {
          return std::optional<std::string>(std::string(v));
        },
        {[&](std::string_view v) -> std::optional<std::string> {
           migrations++;
           return std::string(v) + "|v2";
         },
         [&](std::string_view v) -> std::optional<std::string> {
           migrations++;
           return std::string(v) + "|v3";
         }});
    // An old payload in a new envelope, which is what a build writes after
    // loading and resaving partway through a version bump.
    const std::string checksummed = make_string_codec(1).encode("base");
    const auto read = current.decode(checksummed);
    CHECK(read.status == DecodeStatus::Migrated);
    CHECK(read.value == "base|v2|v3");
    CHECK(read.checksum_verified && read.found_version == 1);
    CHECK(migrations == 2);

    // Damage stops before the migrations, so they never see bytes the
    // checksum already refused.
    migrations = 0;
    const auto refused =
        current.decode(flip(checksummed, checksummed.size() - 1));
    CHECK(refused.status == DecodeStatus::Corrupt);
    CHECK(migrations == 0);

    // The same chain under an unchecksummed envelope still runs.
    const auto legacy = current.decode("afterhours-storage-codec/1\n1\nbase");
    CHECK(legacy.status == DecodeStatus::Migrated &&
          legacy.value == "base|v2|v3" && !legacy.checksum_verified);
  }

  {
    // Payloads stay verbatim: binary, newlines, and empty all round-trip.
    for (const std::string &payload :
         {std::string("a\nb\0c", 5), std::string{}, std::string("\n\n\n"),
          std::string(4096, 'x')}) {
      const auto read = strings.decode(strings.encode(payload));
      CHECK(read.ok() && read.value == payload && read.checksum_verified);
    }
  }

  printf("%d/%d checks passed\n", passed, run);
  if (passed != run) {
    printf("SOME TESTS FAILED!\n");
    return 1;
  }
  printf("ALL TESTS PASSED.\n");
  return 0;
}

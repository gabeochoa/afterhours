#include <afterhours/src/plugins/storage_codec.h>

#include <charconv>
#include <cstdio>
#include <optional>
#include <string>

using afterhours::storage::Codec;
using afterhours::storage::DecodeStatus;

namespace {

int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}

struct Prefs {
  int volume = 0;
  int brightness = 0;
  bool operator==(const Prefs &) const = default;
};

std::optional<Prefs> decode_prefs(std::string_view text) {
  Prefs out;
  bool have_volume = false, have_brightness = false;
  while (!text.empty()) {
    const auto semi = text.find(';');
    const auto field = text.substr(0, semi);
    const auto eq = field.find('=');
    if (eq == std::string_view::npos) return std::nullopt;
    int value = 0;
    const auto num = field.substr(eq + 1);
    const auto r =
        std::from_chars(num.data(), num.data() + num.size(), value);
    if (r.ec != std::errc{} || r.ptr != num.data() + num.size())
      return std::nullopt;
    if (field.substr(0, eq) == "volume") {
      out.volume = value;
      have_volume = true;
    } else if (field.substr(0, eq) == "brightness") {
      out.brightness = value;
      have_brightness = true;
    } else {
      return std::nullopt;
    }
    if (semi == std::string_view::npos) break;
    text.remove_prefix(semi + 1);
  }
  if (!have_volume || !have_brightness) return std::nullopt;
  return out;
}

Codec<Prefs> prefs_codec() {
  return Codec<Prefs>(
      2,
      [](const Prefs &p) {
        return "volume=" + std::to_string(p.volume) +
               ";brightness=" + std::to_string(p.brightness);
      },
      decode_prefs,
      {
       [](std::string_view v1) -> std::optional<std::string> {
         if (v1.rfind("volume=", 0) != 0) return std::nullopt;
         return std::string(v1) + ";brightness=100";
       }});
}

}

int main() {
  const auto codec = prefs_codec();

  const Prefs want{7, 42};
  const auto encoded = codec.encode(want);
  check(afterhours::storage::peek_version(encoded) == 2, "peek_version");
  const auto round = codec.decode(encoded);
  check(round.status == DecodeStatus::Ok, "round-trip status Ok");
  check(round.ok() && !round.migrated(), "round-trip ok/not migrated");
  check(round.value && *round.value == want, "round-trip value");
  check(round.found_version == 2 && round.current_version == 2,
        "round-trip versions");

  const std::string v1 = "afterhours-storage-codec/1\n1\nvolume=5";
  const auto migrated = codec.decode(v1);
  check(migrated.status == DecodeStatus::Migrated, "v1 status Migrated");
  check(migrated.value && *migrated.value == Prefs{5, 100},
        "v1 migrated value gets the v2 default");
  check(migrated.found_version == 1, "v1 found_version");
  check(migrated.value &&
            codec.decode(codec.encode(*migrated.value)).status ==
                DecodeStatus::Ok,
        "migrated value re-encodes as current");

  for (const std::string bad :
       {"", "volume=5", "afterhours-storage-codec/1\nx\nvolume=5",
        "afterhours-storage-codec/1\n0\nvolume=5",
        "afterhours-storage-codec/1\n2\ngarbage",
        "afterhours-storage-codec/1\n2\nvolume=5" }) {
    const auto r = codec.decode(bad);
    check(r.status == DecodeStatus::Corrupt && !r.value,
          "corrupt input is Corrupt with no value");
  }

  const auto too_new =
      codec.decode("afterhours-storage-codec/1\n3\nvolume=9;brightness=9");
  check(too_new.status == DecodeStatus::TooNew, "v3 status TooNew");
  check(!too_new.ok() && !too_new.value, "TooNew carries no value");
  check(too_new.found_version == 3, "TooNew found_version");

  const Codec<Prefs> no_migration(
      2, [](const Prefs &p) { return std::to_string(p.volume); },
      decode_prefs);
  check(no_migration.decode(v1).status == DecodeStatus::Corrupt,
        "missing migration is Corrupt");

  auto strings = afterhours::storage::make_string_codec(
      3, {[](std::string_view s) -> std::optional<std::string> {
            return std::string(s) + "|v2";
          },
          [](std::string_view s) -> std::optional<std::string> {
            return std::string(s) + "|v3";
          }});
  const auto chained =
      strings.decode("afterhours-storage-codec/1\n1\nbase");
  check(chained.status == DecodeStatus::Migrated &&
            chained.value == "base|v2|v3",
        "migration chain runs in order");
  auto broken = afterhours::storage::make_string_codec(
      2, {[](std::string_view) -> std::optional<std::string> {
        return std::nullopt;
      }});
  check(broken.decode("afterhours-storage-codec/1\n1\nbase").status ==
            DecodeStatus::Corrupt,
        "failing migration is Corrupt");

  const std::string binary("a\nb\0c", 5);
  const auto bin_codec = afterhours::storage::make_string_codec(1);
  const auto bin = bin_codec.decode(bin_codec.encode(binary));
  check(bin.ok() && bin.value == binary, "binary payload round-trips");

  auto adopting = prefs_codec();
  adopting.legacy_decode([](std::string_view text) -> std::optional<Prefs> {
    return text == "v=5" ? std::optional(Prefs{5, 100}) : std::nullopt;
  });
  const auto legacy = adopting.decode("v=5");
  check(legacy.status == DecodeStatus::Legacy && legacy.ok() &&
            legacy.migrated() && legacy.found_version == 0 &&
            legacy.value == Prefs{5, 100},
        "unversioned input is usable Legacy, version 0, flagged for rewrite");
  check(legacy.value &&
            adopting.decode(adopting.encode(*legacy.value)).status ==
                DecodeStatus::Ok,
        "legacy re-encodes as the current envelope");
  // Damaged/truncated envelopes must not fall through to the legacy decoder.
  for (const char *bad : {"v=x", "", "afterhours-storage-codec/1\nx\nv=5",
                          "afterhours-storage-codec/1"})
    check(adopting.decode(bad).status == DecodeStatus::Corrupt, bad);
  check(codec.decode("v=5").status == DecodeStatus::Corrupt,
        "without a hook, unversioned input stays Corrupt");

  auto reviews = afterhours::storage::make_string_codec(1);
  reviews.legacy_decode([](std::string_view text) {
    return std::optional(std::string(text));
  });
  reviews.validate([](const std::string &repo) -> std::optional<std::string> {
    return repo == "expected" ? std::nullopt
                              : std::optional("review file belongs to " + repo);
  });
  check(reviews.decode(reviews.encode("expected")).ok(),
        "matching identity decodes");
  const auto copied = reviews.decode(reviews.encode("other"));
  check(copied.status == DecodeStatus::Rejected && !copied.value &&
            copied.message.find("other") != std::string::npos,
        "a copied file is Rejected with the reason, not Corrupt");
  check(reviews.decode("other").status == DecodeStatus::Rejected,
        "identity is validated on the legacy path too");
  check(reviews.decode("expected").status == DecodeStatus::Legacy,
        "matching legacy identity decodes");
  check(afterhours::storage::to_string(DecodeStatus::Legacy) ==
                std::string_view("Legacy") &&
            afterhours::storage::to_string(DecodeStatus::Rejected) ==
                std::string_view("Rejected"),
        "new statuses have names");

  if (failures == 0) std::printf("storage_codec_test: all passed\n");
  return failures ? 1 : 0;
}

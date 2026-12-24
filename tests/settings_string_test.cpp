// plant G3(a): settings as a string, with nothing set up first.
//
// This file includes settings_string.h and the standard library, and that's
// the whole setup. There's no Entity, no SystemManager and no singleton
// anywhere below, because that's the case plant is in: a callback app with
// one save blob can't register a plugin to get its volume back.
#include <afterhours/src/plugins/settings_string.h>

#include <cstdio>
#include <stdexcept>
#include <string>

namespace {
int checks = 0;
int failures = 0;
void check(bool ok, const char *what) {
  ++checks;
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}

// The shape plant asked for: a couple of volumes and a flag.
struct Plant {
  int volume = 50;
  std::string name = "hi";
  bool static_ripe = false;
  bool explode = false;
  static Plant from_json(const json &j) {
    Plant p;
    p.volume = j.value("volume", 50);
    p.name = j.value("name", std::string("hi"));
    p.static_ripe = j.value("static_ripe", false);
    return p;
  }
  json to_json() const {
    if (explode) throw std::runtime_error("to_json said no");
    return {{"volume", volume},
            {"name", name},
            {"static_ripe", static_ripe}};
  }
  std::string to_string() const {
    if (explode) throw std::runtime_error("to_string said no");
    return std::to_string(volume) + "|" + name + "|" +
           (static_ripe ? "1" : "0");
  }
  static Plant from_string(const std::string &s) {
    size_t a = s.find('|'), b = s.rfind('|');
    if (a == std::string::npos || a == b)
      throw std::runtime_error("not a plant settings string");
    Plant p;
    p.volume = std::stoi(s.substr(0, a));
    p.name = s.substr(a + 1, b - a - 1);
    p.static_ripe = s.substr(b + 1) == "1";
    return p;
  }
};
} // namespace

int main() {
  namespace ss = afterhours::settings_string;

  // Round trip, fresh text.
  Plant want{80, "wasteland", true, false};
  auto text = ss::serialize_json(want);
  check(text.has_value(), "serialize_json returns text");
  check(text && text->find("\"volume\": 80") != std::string::npos,
        "volume is in the text");
  check(text && text->find("\"static_ripe\": true") != std::string::npos,
        "flag is in the text");
  Plant got{};
  check(text && ss::deserialize_json(*text, got), "round trip parses");
  check(got.volume == 80 && got.name == "wasteland" && got.static_ripe,
        "round trip values match exactly");
  check(text && ss::serialize_json(got) == text,
        "second serialize is byte-identical");

  // The web case in miniature: settings ride inside a blob the game owns,
  // which is the whole reason a string was asked for.
  std::string blob = "{\"run\": 7, \"settings\": " + *text + "}";
  auto outer = json::parse(blob);
  Plant from_blob{};
  check(ss::deserialize_json(outer["settings"].dump(), from_blob),
        "settings parse back out of someone else's blob");
  check(from_blob.volume == 80 && outer["run"].get<int>() == 7,
        "blob kept its own key and the settings");

  // Comments and trailing commas, then the previous text handed back.
  const std::string original =
      "// user settings -- do not lose me\n"
      "{\n"
      "  // loudness\n"
      "  \"volume\": 50,\n"
      "  \"name\": \"hi\",   /* inline */\n"
      "  \"static_ripe\": false,\n"
      "  \"removed_long_ago\": 1234,\n"
      "}\n";
  Plant loaded{};
  check(ss::deserialize_json(original, loaded),
        "comments and trailing comma parse");
  check(loaded.volume == 50 && loaded.name == "hi" && !loaded.static_ripe,
        "unknown key doesn't disturb the known ones");
  loaded.volume = 81;
  auto resaved = ss::serialize_json(loaded, original);
  check(resaved.has_value(), "reserialize with previous text");
  // Exactly what the file save promises, since it's the same code now.
  check(resaved &&
            resaved->find("// user settings -- do not lose me") !=
                std::string::npos,
        "header comment kept");
  check(resaved && resaved->find("// loudness") != std::string::npos &&
            resaved->find("/* inline */") != std::string::npos,
        "inner comments kept");
  check(resaved && resaved->find("\"volume\": 81") != std::string::npos,
        "changed value written");
  check(resaved && resaved->find("\"name\": \"hi\",") != std::string::npos,
        "unchanged line byte-stable");
  // Not a wishlist item, just the truth: splice drops members the new
  // document doesn't carry, so an unknown key doesn't survive a save here
  // any more than it does in the file.
  check(resaved &&
            resaved->find("removed_long_ago") == std::string::npos,
        "unknown key dropped on save, same as the file path");

  // A previous text we can't use isn't an error, it's just a fresh dump.
  auto fresh = ss::serialize_json(loaded, "{ this was never json");
  check(fresh && fresh->find("\"volume\": 81") != std::string::npos,
        "unusable previous text falls back to a fresh dump");

  // Malformed input: false, an error worth reading, and the caller's good
  // settings still standing.
  Plant keeper{7, "keep me", true, false};
  std::string error;
  check(!ss::deserialize_json("{ \"volume\": oops,, }", keeper, &error),
        "malformed JSON refused");
  check(!error.empty(), "malformed JSON says why");
  check(keeper.volume == 7 && keeper.name == "keep me" && keeper.static_ripe,
        "failed parse leaves the caller untouched");
  check(!ss::deserialize_json("", keeper), "empty text refused");
  check(keeper.volume == 7, "empty text leaves the caller untouched");
  check(!ss::deserialize_json("{\"volume\": 80", keeper),
        "truncated text refused");

  // Missing keys are the data type's defaults, not an error: an old blob
  // from before static_ripe existed still loads.
  Plant old{1, "x", true, false};
  check(ss::deserialize_json("{\"volume\": 33}", old), "partial blob loads");
  check(old.volume == 33 && old.name == "hi" && !old.static_ripe,
        "missing keys take the type's defaults");
  Plant empty_object{};
  check(ss::deserialize_json("{}", empty_object),
        "empty object is all defaults");
  check(empty_object.volume == 50, "empty object volume is the default");

  // A throwing serializer returns nothing instead of half a string.
  Plant bad{1, "x", false, true};
  std::string ser_error;
  check(!ss::serialize_json(bad, {}, &ser_error).has_value(),
        "throwing to_json gives no text");
  check(ser_error == "to_json said no", "throwing to_json reports its words");

  // The raw format and the macro-picked default. With no format macro
  // defined the default is the raw string, which is what
  // settings::load()/save() have always done -- surprising, but matching
  // it beats inventing a second default.
  auto raw = ss::serialize_raw(want);
  check(raw && *raw == "80|wasteland|1", "raw string is the type's own");
  Plant raw_back{};
  check(raw && ss::deserialize_raw(*raw, raw_back) && raw_back.volume == 80 &&
            raw_back.name == "wasteland" && raw_back.static_ripe,
        "raw round trip");
  Plant raw_keeper{7, "keep me", false, false};
  check(!ss::deserialize_raw("no pipes here", raw_keeper) &&
            raw_keeper.volume == 7,
        "bad raw string refused, caller untouched");
  check(!ss::serialize_raw(bad).has_value(), "throwing to_string gives no text");
#if !defined(AFTERHOURS_SETTINGS_OUTPUT_JSON) &&                              \
    !defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
  check(ss::serialize(want) == raw,
        "default serialize matches settings::save's raw default");
  Plant via_default{};
  check(ss::deserialize("12|desert|0", via_default) &&
            via_default.volume == 12 && via_default.name == "desert",
        "default deserialize reads the raw string");
#endif

  std::printf("settings_string_test %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}

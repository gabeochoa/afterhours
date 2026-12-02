#include <afterhours/src/plugins/json.h>

#include <cstdio>
#include <map>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

using afterhours::Json;
using afterhours::JsonParseOptions;

enum InputType { Keyboard, Gamepad, GamepadWithAxis };
enum class ScopedInputType { Keyboard = 4 };

static int failures = 0;

static void check(bool ok, const char *what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}

int main() {
  Json parsed = Json::parse(R"({
    "name": "afterhours",
    "volume": 42,
    "muted": false,
    "ratio": 0.5,
    "tags": ["a", "b"],
    "window": {"w": 1280, "h": 720}
  })");
  check(parsed.is_object(), "parse object");
  check(parsed["name"].get<std::string>() == "afterhours", "string access");
  check(parsed.value("volume", 0) == 42, "value int");
  check(parsed.value("missing", 7) == 7, "value default");
  check(parsed["window"]["h"] == 720, "nested access");
  check(parsed["tags"].get<std::vector<std::string>>() ==
            std::vector<std::string>({"a", "b"}),
        "vector get");
  int item_sum = 0;
  for (const Json &value : Json::array({1, 2, 3})) item_sum += value.get<int>();
  check(item_sum == 6, "array range-for");
  check(Json::parse(R"({"b":1,"a":2})") == Json::parse(R"({"a":2,"b":1})"),
        "object equality ignores key order");
  check(parsed["window"].get<std::map<std::string, int>>() ==
            std::map<std::string, int>({{"h", 720}, {"w", 1280}}),
        "map get");

  static_assert(std::is_same_v<Json::value_type, Json>);
  static_assert(
      std::is_same_v<Json::object_t, std::map<std::string, Json>>);
  static_assert(std::is_same_v<Json::array_t, std::vector<Json>>);
  Json::object_t object_map = parsed.get<Json::object_t>();
  check(object_map.at("name").get<std::string>() == "afterhours",
        "object_t get");
  std::string implicit_string = parsed["name"];
  std::vector<std::string> implicit_vector = parsed["tags"];
  std::map<std::string, int> implicit_map = parsed["window"];
  check(implicit_string == "afterhours", "implicit string conversion");
  check(implicit_vector == std::vector<std::string>({"a", "b"}),
        "implicit vector conversion");
  check(implicit_map.at("w") == 1280, "implicit map conversion");

  Json enum_built = {{"type", InputType::Gamepad},
                     {"scoped", ScopedInputType::Keyboard}};
  check(enum_built["type"].is_number_integer(), "unscoped enum is numeric");
  check(enum_built["type"].get<InputType>() == InputType::Gamepad,
        "unscoped enum get");
  check(enum_built["scoped"].get<ScopedInputType>() ==
            ScopedInputType::Keyboard,
        "scoped enum get");

  std::stringstream stream_input("{ /* yes */ \"stream\": true }");
  Json streamed = Json::parse(stream_input, nullptr, true, true);
  check(streamed["stream"].get<bool>(), "stream parse with comments");

  int iterator_sum = 0;
  std::string iterator_keys;
  Json iterator_object = Json::parse(R"({"a":1,"b":2})");
  for (auto it = iterator_object.begin(); it != iterator_object.end(); ++it) {
    iterator_keys += it.key();
    iterator_sum += it.value().get<int>();
  }
  check(iterator_keys == "ab" && iterator_sum == 3, "iterator key/value");

  check(parsed.type() == Json::value_t::object, "object value_t");
  check(parsed["volume"].type() == Json::value_t::number_unsigned,
        "unsigned value_t");
  check(parsed["ratio"].type() == Json::value_t::number_float,
        "float value_t");
  check(parsed["muted"].type() == Json::value_t::boolean,
        "boolean value_t");
  check(parsed["name"].type() == Json::value_t::string, "string value_t");

  const char range_text[] = R"({"range":[10,20,30]})";
  Json ranged = Json::parse(range_text, range_text + sizeof(range_text) - 1,
                            nullptr, true, false);
  check(ranged["range"][1] == 20, "pointer-range parse");

  Json erasable = Json::parse(R"({"keep":1,"drop":2,"tail":3})");
  auto erase_it = erasable.find("drop");
  check(erase_it != erasable.end() && erase_it.value() == 2, "object find");
  auto after_erase = erasable.erase(erase_it);
  check(!erasable.contains("drop") && erasable.size() == 2, "object erase");
  check(after_erase != erasable.end() && after_erase.key() == "tail",
        "object erase returns following iterator");

  Json erasable_array = Json::array({10, 20, 30});
  auto array_it = erasable_array.begin();
  ++array_it;
  auto array_after = erasable_array.erase(array_it);
  check(erasable_array.size() == 2 && erasable_array[1] == 30,
        "array erase");
  check(array_after != erasable_array.end() && array_after.value() == 30,
        "array erase returns following iterator");

  bool strict_threw = false;
  try {
    (void)Json::parse("{ /* nope */ \"a\": 1, }");
  } catch (const afterhours::JsonError &) {
    strict_threw = true;
  }
  check(strict_threw, "strict parse rejects comments/trailing commas");

  JsonParseOptions tolerant;
  tolerant.allow_comments = true;
  tolerant.allow_trailing_commas = true;
  Json relaxed = Json::parse("{ /* yes */ \"a\": 1, }", tolerant);
  check(relaxed["a"] == 1, "tolerant parse");

  Json built = {{"name", "hi"}, {"count", 3}, {"items", {1, 2, 3}}};
  check(built.is_object(), "initializer object");
  check(built["items"].is_array() && built["items"].size() == 3,
        "initializer nested array");
  built["count"] = 4;
  built["new"] = Json::array({"x", "y"});
  check(built["count"] == 4, "object assignment");
  check(built["new"][1].get<std::string>() == "y", "forced array");

  Json shared = built;
  shared["count"] = 9;
  check(built["count"] == 9, "copies share the document");
  Json independent = built.clone();
  independent["count"] = 1;
  check(built["count"] == 9 && independent["count"] == 1,
        "clone is independent");

  Json merged = Json::object();
  merged.update(built);
  check(merged["name"].get<std::string>() == "hi", "update merges keys");
  check(merged == built, "equality");
  check(merged.type_name() == "object", "type name");
  check(merged.dump().find("\"count\":9") != std::string::npos,
        "compact dump");
  check(merged.dump(2).find("\n  \"name\": \"hi\"") != std::string::npos,
        "pretty dump");

  Json response;
  check(response.empty(), "default null is empty");
  response["jsonrpc"] = "2.0";
  response["result"] = {
      {"content", {{{"type", "text"}, {"text", "pong"}}}}};
  check(response["result"]["content"][0]["text"].get<std::string>() ==
            "pong",
        "MCP-shaped nested initializer");

  if (!failures) std::printf("json_test PASS\n");
  return failures ? 1 : 0;
}

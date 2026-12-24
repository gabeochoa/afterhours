#include <afterhours/src/plugins/json.h>

#include <cstdio>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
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

  // value(key, "fallback") owns its string. It used to deduce const char*
  // and return a pointer into the yyjson document, so the shape a caller
  // naturally stores dangled as soon as the parse went out of scope.
  static_assert(
      std::is_same_v<decltype(parsed.value("name", "fallback")), std::string>);
  static_assert(std::is_same_v<decltype(parsed.value(
                                   "name", std::string_view("fallback"))),
                               std::string>);
  static_assert(
      std::is_same_v<decltype(parsed.value("volume", 0)), int>);
  {
    std::string stored;
    std::string stored_default;
    std::string stored_view;
    {
      Json scoped = Json::parse(
          R"({"name":"a name long enough to leave small-string storage"})");
      stored = scoped.value("name", "fallback");
      stored_default = scoped.value("missing", "fallback");
      stored_view = scoped.value("name", std::string_view("fallback"));
    }
    // Churn the allocator so a borrowed pointer would not survive by luck.
    std::vector<std::string> churn;
    for (int i = 0; i < 256; ++i)
      churn.emplace_back(96, static_cast<char>('a' + i % 26));
    check(stored == "a name long enough to leave small-string storage",
          "value literal fallback owns the present string");
    check(stored_default == "fallback", "value literal fallback default");
    check(stored_view == stored, "value string_view fallback owns too");
  }
  check(Json::parse(R"({"s":"a\u0000b"})").value("s", "fallback").size() == 3,
        "owned value keeps embedded NUL");
  const char *no_fallback = nullptr;
  check(parsed.value("missing", no_fallback).empty(),
        "null char* fallback is an empty string");
  check(std::string_view(parsed["name"].get<const char *>()) == "afterhours",
        "explicit get<const char*> still borrows");
  check(parsed["name"].get<std::string_view>() == "afterhours",
        "explicit get<string_view> still borrows");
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

  Json move_source = Json::parse(R"({"value":7})");
  Json moved_to = std::move(move_source);
  check(moved_to["value"] == 7, "move construction transfers value");
  check(move_source.is_null() && move_source.dump() == "null",
        "moved-from Json is null");
  move_source["reused"] = true;
  check(move_source["reused"].get<bool>(), "moved-from object reuse");
  move_source = Json::array({1, 2});
  check(move_source[1] == 2, "moved-from assignment reuse");

  Json move_assign_source = Json::parse(R"([3,4])");
  Json move_assign_target = Json::parse(R"({"old":true})");
  move_assign_target = std::move(move_assign_source);
  check(move_assign_target[0] == 3, "move assignment transfers value");
  check(move_assign_source.is_null(), "move assignment nulls source");

  std::vector<Json> exchange_values;
  exchange_values.emplace_back(Json::parse(R"({"n":1})"));
  exchange_values.emplace_back(Json::parse(R"({"n":2})"));
  exchange_values.reserve(8);
  check(exchange_values[0]["n"] == 1 && exchange_values[1]["n"] == 2,
        "vector<Json> growth preserves values");
  Json exchanged = std::exchange(exchange_values[0], Json::parse(R"({"n":9})"));
  check(exchanged["n"] == 1 && exchange_values[0]["n"] == 9,
        "std::exchange Json");
  std::optional<Json> optional_value = Json::parse(R"({"ok":true})");
  check(optional_value->operator[]("ok").get<bool>(), "optional<Json>");

  Json vector_built = std::vector<int>{1, 2, 3};
  check(vector_built == Json::array({1, 2, 3}), "vector constructor");
  Json nested_vector_built =
      std::vector<std::vector<std::string>>{{"a"}, {"b", "c"}};
  check(nested_vector_built[1][0].get<std::string>() == "b",
        "nested vector constructor");
  Json with_vector_member;
  with_vector_member["ids"] = std::vector<int>{4, 5};
  check(with_vector_member["ids"][1] == 5, "vector member assignment");

  Json map_built = std::map<std::string, int>{{"a", 1}, {"b", 2}};
  check(map_built["b"] == 2, "map constructor");
  Json unordered_built =
      std::unordered_map<std::string, std::string>{{"name", "yyjson"}};
  check(unordered_built["name"].get<std::string>() == "yyjson",
        "unordered_map constructor");
  Json object_alias_built = Json::object_t{{"x", Json(3)}};
  check(object_alias_built["x"] == 3, "object_t constructor");
  Json array_alias_built = Json::array_t{Json(1), Json("two")};
  check(array_alias_built.size() == 2, "array_t constructor");
  Json with_map_member;
  with_map_member["counts"] = std::map<std::string, int>{{"n", 6}};
  check(with_map_member["counts"]["n"] == 6, "map member assignment");

  Json grown = Json::array({1});
  grown[3] = 7;
  check(grown.size() == 4, "array subscript grows");
  check(grown[1].is_null() && grown[2].is_null() && grown[3] == 7,
        "array growth fills nulls");
  Json grown_from_null;
  grown_from_null[2] = "end";
  check(grown_from_null.is_array() && grown_from_null.size() == 3 &&
            grown_from_null[0].is_null(),
        "null array subscript grows");

  Json indented = Json::parse(R"({"outer":{"inner":1},"items":[1]})");
  check(indented.dump(8).find("\n        \"outer\"") != std::string::npos,
        "dump honors 8-space indent");
  check(indented.dump(1).find("\n \"outer\"") != std::string::npos,
        "dump honors 1-space indent");
  check(indented.dump(1, '\t').find("\n\t\"outer\"") != std::string::npos,
        "dump honors tab indent");
  check(indented.dump(2, '\t').find("\n\t\t\"outer\"") != std::string::npos,
        "dump honors two-tab indent");
  check(Json::array({Json::array({"  keep"})}).dump(8).find("  keep") !=
            std::string::npos,
        "dump indent reflow preserves string spaces");

  Json duplicates = Json::parse(R"({"a":1,"a":2})");
  check(duplicates.size() == 2, "duplicate keys are preserved");
  check(duplicates["a"] == 1, "duplicate key lookup is first-wins");
  duplicates["a"] = 9;
  check(duplicates.dump() == R"({"a":9,"a":2})",
        "duplicate key assignment is first-wins");

  const Json const_parent = Json::parse(R"({"child":1})");
  Json mutable_child = const_parent["child"];
  mutable_child = 2;
  check(const_parent["child"] == 2,
        "const handle still refers to mutable child");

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

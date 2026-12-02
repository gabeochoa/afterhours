#include <afterhours/src/plugins/json.h>

#include <cstdio>
#include <map>
#include <string>
#include <vector>

using afterhours::Json;
using afterhours::JsonParseOptions;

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

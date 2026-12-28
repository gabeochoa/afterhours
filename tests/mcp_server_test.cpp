#define AFTER_HOURS_ENABLE_MCP

#include <afterhours/src/plugins/mcp_server.h>

#include <cstdio>
#include <string>

using afterhours::Json;

static int failures = 0;

static void check(bool ok, const char *what) {
  if (!ok) {
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}

int main() {
  Json tools = afterhours::mcp::detail::get_tools_list();
  check(tools.is_array() && tools.size() >= 5, "tools list is an array");

  Json request = Json::parse(
      R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"ping","arguments":{}}})");
  Json response = afterhours::mcp::detail::handle_request(request);
  check(response["result"]["content"][0]["text"].get<std::string>() == "pong",
        "ping returns pong");
  check(response.dump().find("\"pong\"") != std::string::npos,
        "ping response serializes");

  Json init_request = Json::parse(
      R"({"jsonrpc":"2.0","id":1,"method":"initialize"})");
  Json init_response = afterhours::mcp::detail::handle_request(init_request);
  check(init_response["result"]["serverInfo"]["name"].get<std::string>() ==
            "afterhours-game",
        "initialize returns server info");

  if (!failures) std::printf("mcp_server_test PASS\n");
  return failures ? 1 : 0;
}

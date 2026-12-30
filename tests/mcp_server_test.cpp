#define AFTER_HOURS_ENABLE_MCP

#include <afterhours/src/plugins/mcp_server.h>

#include <cstdio>
#include <string>
#ifndef _WIN32
#include <unistd.h>
#endif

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

  // The tool schema requires integer x/y and a left/right button. A bad
  // request must come back as invalid params, not click (0, 0), truncate a
  // coordinate, overflow an int cast, or throw out of the dispatcher.
  int clicks = 0;
  int moves = 0;
  afterhours::mcp::detail::g_config.mouse_click =
      [&](int, int, int) { ++clicks; };
  afterhours::mcp::detail::g_config.mouse_move = [&](int, int) { ++moves; };
  const auto invalid_params = [&](const char *text) {
    Json res;
    try {
      res = afterhours::mcp::detail::handle_request(Json::parse(text));
    } catch (...) {
      return false;
    }
    return res.contains("error") && res["error"]["code"].get<int>() == -32602;
  };
  check(invalid_params(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"mouse_click","arguments":{}}})"),
        "mouse_click without coordinates is invalid params");
  check(invalid_params(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"mouse_click","arguments":{"x":1,"y":2,"button":"middle"}}})"),
        "mouse_click with a button outside the enum is invalid params");
  check(invalid_params(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"mouse_move","arguments":{"x":"1","y":2}}})"),
        "mouse_move with a string coordinate is invalid params");
  check(invalid_params(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"mouse_move","arguments":{"x":1.5,"y":2}}})"),
        "mouse_move with a fractional coordinate is invalid params");
  check(invalid_params(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"mouse_move","arguments":{"x":3000000000,"y":2}}})"),
        "mouse_move with a coordinate outside int is invalid params");
  check(invalid_params(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":"nope"})"),
        "tools/call with non-object params is invalid params");
  check(clicks == 0 && moves == 0, "invalid tool params never reach the game");
  check(invalid_params(R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"key_press","arguments":{"key":3}}})"),
        "key_press with a non-string key is invalid params");
  Json good = afterhours::mcp::detail::handle_request(Json::parse(
      R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"mouse_click","arguments":{"x":1,"y":2,"button":"right"}}})"));
  check(good.contains("result") && clicks == 1, "valid mouse_click still runs");

  // JSON-RPC id rules: a request without an id is a notification and gets
  // no reply even when it fails, while a parse error replies with id null.
  Json note = afterhours::mcp::detail::handle_request(Json::parse(
      R"({"jsonrpc":"2.0","method":"no/such"})"));
  check(note.empty(), "a notification gets no reply");
  Json exit_note = afterhours::mcp::detail::handle_request(Json::parse(
      R"({"jsonrpc":"2.0","method":"tools/call","params":{"name":"exit","arguments":{}}})"));
  check(exit_note.empty() && afterhours::mcp::exit_requested(),
        "a notification still runs, just silently");
  Json malformed = afterhours::mcp::detail::handle_request(Json::parse("[]"));
  check(malformed["error"]["code"].get<int>() == -32600 &&
            malformed.contains("id") && malformed["id"].is_null(),
        "a non-object request is invalid request with id null");
#ifndef _WIN32
  {
    int fds[2];
    check(pipe(fds) == 0, "pipe for parse error");
    afterhours::mcp::detail::g_stdout_fd = fds[1];
    afterhours::mcp::detail::process_message("{not json");
    afterhours::mcp::detail::g_stdout_fd = -1;
    close(fds[1]);
    char buf[512] = {};
    const auto n = read(fds[0], buf, sizeof(buf) - 1);
    close(fds[0]);
    Json parsed = Json::parse(n > 0 ? std::string(buf, n) : "{}");
    check(parsed["error"]["code"].get<int>() == -32700 &&
              parsed.contains("id") && parsed["id"].is_null(),
          "a parse error replies with id null");
  }
#endif

  // Re-initializing after an exit must not inherit the old exit request or
  // a half-read input line from the previous session.
  afterhours::mcp::detail::g_input_buffer = "{\"partial";
  afterhours::mcp::init({});
  check(!afterhours::mcp::exit_requested(), "init clears a previous exit request");
  check(afterhours::mcp::detail::g_input_buffer.empty(),
        "init clears buffered partial input");
  afterhours::mcp::shutdown();

  if (!failures) std::printf("mcp_server_test PASS\n");
  return failures ? 1 : 0;
}

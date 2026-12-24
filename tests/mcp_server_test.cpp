#define AFTER_HOURS_ENABLE_MCP

#include <afterhours/src/plugins/mcp_server.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#ifndef _WIN32
#include <unistd.h>
#endif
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

#ifndef _WIN32
  // stdout carries JSON-RPC once the server is up, so init() has to move
  // library logs to stderr itself. Captured for real, because a flag that
  // says stderr while the bytes go to stdout is the bug this replaces.
  {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "afterhours-mcp-stderr";
    fs::create_directories(dir);
    const int saved_out = dup(STDOUT_FILENO);
    const int saved_err = dup(STDERR_FILENO);
    std::fflush(nullptr);
    FILE *out = std::fopen((dir / "stdout.txt").c_str(), "w");
    FILE *err = std::fopen((dir / "stderr.txt").c_str(), "w");
    dup2(fileno(out), STDOUT_FILENO);
    dup2(fileno(err), STDERR_FILENO);

    afterhours::mcp::init(afterhours::mcp::MCPConfig{});
    log_info("a library line that must not reach the protocol");
    log_warn("neither must this one");
    std::fflush(nullptr);
    dup2(saved_out, STDOUT_FILENO);
    dup2(saved_err, STDERR_FILENO);
    std::fclose(out);
    std::fclose(err);
    close(saved_out);
    close(saved_err);
    afterhours::mcp::shutdown();

    const auto read = [&](const char *name) {
      std::ifstream in(dir / name);
      return std::string((std::istreambuf_iterator<char>(in)),
                         std::istreambuf_iterator<char>());
    };
    check(read("stdout.txt").empty(), "nothing logged reaches stdout");
    const std::string logged = read("stderr.txt");
    check(logged.find("must not reach the protocol") != std::string::npos &&
              logged.find("neither must this one") != std::string::npos,
          "both levels land on stderr");
    check(afterhours::log_to_stderr(), "the switch reports itself on");
    afterhours::set_log_to_stderr(false);
    fs::remove_all(dir);
  }
#endif

  if (!failures) std::printf("mcp_server_test PASS\n");
  return failures ? 1 : 0;
}

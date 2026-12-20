#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <afterhours/src/log_file.h>
#include <afterhours/src/plugins/crash_handler.h>
#include <afterhours/src/plugins/redaction.h>
#include <afterhours/src/plugins/telemetry.h>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;
static void check(bool c, const std::string &w) {
  checks_run++;
  if (c) checks_passed++; else fprintf(stderr, "  FAIL: %s\n", w.c_str());
}
static void check_clean(const std::string &out, const std::string &secret,
                        const std::string &w) {
  // No partial leak either: no long slice of the secret may survive.
  bool clean = out.find(secret) == std::string::npos;
  if (secret.size() >= 8)
    for (std::size_t i = 0; i + 8 <= secret.size(); i++)
      clean = clean && out.find(secret.substr(i, 8)) == std::string::npos;
  check(clean, w + " (got: " + out + ")");
}

int main() {
  const std::string password = "hunter2correcthorse";
  const std::string token = "sk-Live9f3Kq8Zx2Wm7Np4Rt6Yv1Bc5Hd8";
  const std::string jwt =
      "eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiIxMjM0NTY3ODkwIn0.SflKxwRJSMeKKF2QT4fwpMeJf36POk6yJVadQssw5c";

  {
    auto out = redaction::redact("clone https://gabe:" + password +
                                 "@github.com/gabeochoa/kart.git done");
    check_clean(out, password, "url userinfo password");
    check(out.find("gabe:") == std::string::npos &&
              out.find("@github.com/gabeochoa/kart.git") != std::string::npos,
          "userinfo goes, host and path stay");
    check(redaction::redact("see https://example.com/path@2x.png?w=100") ==
              "see https://example.com/path@2x.png?w=100",
          "an @ in a path isn't userinfo");
    check(redaction::redact("https://example.com/?email=a@example.org") ==
              "https://example.com/?email=a@example.org",
          "an @ in a query isn't userinfo");
  }
  {
    auto out = redaction::redact("Authorization: Bearer " + token +
                                 "\nContent-Type: text/plain");
    check_clean(out, token, "authorization header");
    check(out.find("Content-Type: text/plain") != std::string::npos,
          "the next header survives");
    check_clean(redaction::redact("cookie: session=" + token + "; theme=dark\nok"),
                token, "cookie header");
    check_clean(redaction::redact("retrying with Bearer " + token + " now"),
                token, "bare bearer");
    check(redaction::redact("the bearer of good news arrived") ==
              "the bearer of good news arrived",
          "prose about a bearer stays");
  }
  {
    check_clean(redaction::redact("export NAVI_API_KEY=" + token), token,
                "env assignment");
    check_clean(redaction::redact("--token=" + token + " --verbose"), token,
                "flag with equals");
    check(redaction::redact("--token=" + token + " --verbose")
                  .find("--verbose") != std::string::npos,
          "the next flag survives");
    check_clean(redaction::redact("GET /x?access_token=" + token + "&page=2"),
                token, "query token");
    check(redaction::redact("GET /x?access_token=" + token + "&page=2")
                  .find("&page=2") != std::string::npos,
          "the rest of the query survives");
    check_clean(redaction::redact("{\"password\": \"" + password +
                                  "\", \"user\": \"gabe\"}"),
                password, "json password");
    check_clean(
        redaction::redact("password=\"correct horse battery staple\" ok"),
        "correct horse battery staple", "quoted value with spaces");
    check_clean(redaction::redact("password='correct horse battery' ok"),
                "correct horse battery", "single quoted value");
    check_clean(redaction::redact("X-Api-Key: " + token), token, "x-api-key");
    check_clean(redaction::redact("client_secret: " + token), token,
                "client secret");
  }
  {
    check_clean(redaction::redact("jwt " + jwt + " expired"), jwt, "jwt");
    check_clean(redaction::redact("key " + token + " rejected"), token,
                "long opaque token");
    const std::string normal =
        "loaded /Users/gabeochoa/Library/Application Support/kart/save.json "
        "at 0e226183cc889090f0593039b9a20b9be7dda460 in "
        "UpdateTriggerVolumesSystem, token_count=42, secretary=alice, "
        "the password field is empty";
    check(redaction::redact(normal) == normal,
          "paths, hashes, symbols, and lookalike words stay: " +
              redaction::redact(normal));
  }
  {
    std::vector<std::string> arguments = {"git", "push", "--token", token,
                                          "https://gabe:" + password +
                                              "@github.com/x.git"};
    auto safe = redaction::redact_command(
        arguments, "remote echoed " + token + " and " + password,
        "failed for " + password);
    check_clean(safe.command, token, "flag value in the next argument");
    check_clean(safe.command, password, "argument userinfo");
    check_clean(safe.output, token, "bare echo in output");
    check_clean(safe.output, password, "bare password echo in output");
    check_clean(safe.error, password, "bare echo in error");
    check(safe.command.find("--token <redacted>") != std::string::npos,
          "the flag itself stays readable");
  }
  {
    check(redaction::is_secret_key("user_password"), "user_password is secret");
    check(redaction::is_secret_key("api_token"), "api_token is secret");
    check(!redaction::is_secret_key("token_count"), "token_count isn't");
    check(!redaction::is_secret_key("level"), "level isn't");
  }

  // The seams: a log file a tester sends back, the crash tail, and
  // telemetry fields all get the redacted line.
  {
    const auto path =
        std::filesystem::temp_directory_path() / "afh_redaction_test.txt";
    std::filesystem::remove(path);
    log_info("connecting with token={}", token);
    log_file::open(path.string().c_str());
    std::ifstream in(path);
    std::ostringstream ss;
    ss << in.rdbuf();
    check_clean(ss.str(), token, "buffered log file line");
    log_file::close();
    std::filesystem::remove(path);
  }
  {
    crash::detail::tail_append("[INFO]",
                               ("crash tail token=" + token).c_str());
    const auto count = crash::detail::tail_written();
    check_clean(crash::detail::tail_lines()[(count - 1) % 48], token,
                "crash tail line");
  }
  {
    struct Capture : TelemetryProvider {
      TelemetryFields query;
      bool send_get(const std::string &, const TelemetryFields &q) override {
        query = q;
        return true;
      }
    };
    auto capture = std::make_unique<Capture>();
    Capture *captured = capture.get();
    telemetry::init({.endpoint = "http://example.com/t"}, std::move(capture));
    telemetry::track_custom("login", {{"user_password", password},
                                      {"note", "token=" + token},
                                      {"level", "kart-3"}});
    SystemManager sm;
    telemetry::register_update_systems(sm);
    sm.run(0.016f);
    check(captured->query["user_password"] == redaction::MASK,
          "telemetry masks a secret field whole");
    check_clean(captured->query["note"], token, "telemetry redacts values");
    check(captured->query["level"] == "kart-3", "ordinary fields stay");
    check(!captured->query["session"].empty(), "the session id still goes");
    telemetry::shutdown();
  }

  printf("redaction_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

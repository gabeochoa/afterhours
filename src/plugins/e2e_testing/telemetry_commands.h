// Opt-in telemetry commands for E2E scripts, built so a script can't reach
// a real endpoint by accident.
//
// telemetry_capture comes first: it stops the worker thread and swaps the
// transport for an in-memory one, and every command that changes anything
// refuses to run until a script has done that. Inspection works either way,
// and it reports counts and names only, never the endpoint, an identifier
// or a property value.
//
//   telemetry_capture success
//   expect_telemetry_consent unset
//   telemetry_set_consent allowed
//   telemetry_track level_finished level=3
//   expect_telemetry_queued 1
//   telemetry_flush
//   expect_telemetry_batches 1
//   expect_telemetry_sent_event level_finished
//
// Capture is one-way for the process. The command pack doesn't know what
// transport a game had, so it can't honestly put it back; events tracked
// after capture go to memory and the spool rules still apply to them.
#pragma once

#include <algorithm>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <vector>

#include "../../logging.h"
#include "../telemetry.h"
#include "pending_command.h"

namespace afterhours {
namespace testing {
namespace telemetry_commands {

struct CapturedBatch {
  std::string body;
  std::string content_type;
};

struct Capture {
  bool active = false;
  TelemetryPostOutcome outcome = TelemetryPostOutcome::Success;
  std::vector<CapturedBatch> batches;
};

inline Capture &capture() {
  static Capture value;
  return value;
}

inline void reset_capture_for_testing() { capture() = {}; }

inline std::size_t sent_event_count(const std::string &name) {
  const std::string needle =
      "\"event\":" + telemetry_detail::json_string(name);
  std::size_t count = 0;
  for (const auto &batch : capture().batches) {
    std::size_t at = 0;
    while ((at = batch.body.find(needle, at)) != std::string::npos) {
      ++count;
      at += needle.size();
    }
  }
  return count;
}

namespace detail {

struct CaptureTransport : TelemetryTransport {
  TelemetryPostResult post(const std::string &, const std::string &body,
                           const std::string &content_type, int) override {
    capture().batches.push_back({body, content_type});
    switch (capture().outcome) {
      case TelemetryPostOutcome::Success:
        return TelemetryPostResult::success();
      case TelemetryPostOutcome::Retryable:
        return TelemetryPostResult::retryable(503);
      case TelemetryPostOutcome::Permanent:
        return TelemetryPostResult::permanent(400);
    }
    return TelemetryPostResult::retryable();
  }
  std::string_view name() const override { return "e2e-capture"; }
};

inline bool require_capture(PendingE2ECommand &cmd) {
  if (capture().active) return true;
  cmd.fail(cmd.name +
           ": run telemetry_capture first, so this script can't reach a "
           "real endpoint");
  return false;
}

inline bool exact_args(PendingE2ECommand &cmd, std::size_t count,
                       const std::string &usage) {
  if (cmd.args.size() == count) return true;
  cmd.fail("Usage: " + usage);
  return false;
}

inline bool count_arg(PendingE2ECommand &cmd, std::size_t index,
                      std::int64_t &out) {
  const auto value = cmd.maybe_arg_as<int>(index);
  // stoi would accept "2x", so require the whole word to be digits.
  const std::string &text = cmd.arg(index);
  const bool digits =
      !text.empty() &&
      std::all_of(text.begin(), text.end(),
                  [](unsigned char c) { return c >= '0' && c <= '9'; });
  if (!value || !digits) {
    cmd.fail(std::format("{}: '{}' isn't a count", cmd.name, text));
    return false;
  }
  out = *value;
  return true;
}

inline void expect_count(PendingE2ECommand &cmd, const std::string &what,
                         std::int64_t got, std::int64_t want) {
  cmd.expect(got == want,
             std::format("{}: {} is {}, expected {}", cmd.name, what, got,
                         want));
}

}  // namespace detail

struct HandleTelemetryCommands : System<PendingE2ECommand> {
  void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
    if (cmd.is_consumed()) return;
    const std::string &name = cmd.name;
    static constexpr const char *known[] = {
        "telemetry_capture",        "telemetry_set_consent",
        "telemetry_track",          "telemetry_flush",
        "telemetry_clear",          "telemetry_status",
        "expect_telemetry_consent", "expect_telemetry_queued",
        "expect_telemetry_batches", "expect_telemetry_counter",
        "expect_telemetry_queued_event",
        "expect_telemetry_no_queued_event",
        "expect_telemetry_sent_event", "expect_telemetry_sent_count",
        "expect_telemetry_install_id", "expect_telemetry_endpoint"};
    if (std::none_of(std::begin(known), std::end(known),
                     [&](const char *candidate) { return name == candidate; }))
      return;  // a game command with a similar prefix isn't ours
    if (!telemetry::initialized()) {
      cmd.fail(name + ": telemetry isn't initialized");
      return;
    }

    if (name == "telemetry_capture") {
      if (cmd.args.size() > 1) {
        cmd.fail("Usage: telemetry_capture [success|retryable|permanent]");
        return;
      }
      const std::string outcome = cmd.has_args(1) ? cmd.arg(0) : "success";
      if (outcome == "success")
        capture().outcome = TelemetryPostOutcome::Success;
      else if (outcome == "retryable")
        capture().outcome = TelemetryPostOutcome::Retryable;
      else if (outcome == "permanent")
        capture().outcome = TelemetryPostOutcome::Permanent;
      else {
        cmd.fail("Usage: telemetry_capture [success|retryable|permanent]");
        return;
      }
      if (!capture().active) {
        // Stop the worker before the swap, so no attempt can still be
        // holding the real transport when the script starts driving.
        telemetry::set_background_flush(false);
        telemetry::set_transport(
            std::make_unique<detail::CaptureTransport>());
        capture().active = true;
      }
      cmd.consume();
      return;
    }

    if (name == "telemetry_set_consent") {
      if (!detail::exact_args(cmd, 1,
                              "telemetry_set_consent unset|allowed|denied") ||
          !detail::require_capture(cmd))
        return;
      const auto consent = telemetry_consent_from_name(cmd.arg(0));
      if (!consent) {
        cmd.fail("Usage: telemetry_set_consent unset|allowed|denied");
        return;
      }
      telemetry::set_consent(*consent);
      cmd.consume();
      return;
    }

    if (name == "telemetry_track") {
      if (!cmd.has_args(1)) {
        cmd.fail("Usage: telemetry_track <event> [key=value ...]");
        return;
      }
      if (!detail::require_capture(cmd)) return;
      TelemetryProps props;
      for (std::size_t i = 1; i < cmd.args.size(); ++i) {
        const std::size_t equal = cmd.arg(i).find('=');
        if (equal == std::string::npos || equal == 0) {
          cmd.fail(std::format("telemetry_track: '{}' isn't key=value",
                               cmd.arg(i)));
          return;
        }
        props[cmd.arg(i).substr(0, equal)] = cmd.arg(i).substr(equal + 1);
      }
      // A refused event is usually the thing under test (consent), so the
      // command succeeds and expect_telemetry_queued makes the claim.
      (void)telemetry::track_event(cmd.arg(0), props);
      cmd.consume();
      return;
    }

    if (name == "telemetry_flush" || name == "telemetry_clear") {
      if (!detail::exact_args(cmd, 0, name) || !detail::require_capture(cmd))
        return;
      if (name == "telemetry_flush")
        telemetry::flush();
      else
        telemetry::clear();
      cmd.consume();
      return;
    }

    if (name == "telemetry_status") {
      if (!detail::exact_args(cmd, 0, "telemetry_status")) return;
      const auto status = telemetry::status();
      log_info("telemetry: consent={} queued={} spool_bytes={} "
               "sent_batches={} dropped={} refused={} failures={}",
               telemetry_consent_name(status.consent), status.queued,
               status.spool_bytes, status.sent_batches,
               status.dropped_events, status.refused_events,
               status.consecutive_failures);
      cmd.consume();
      return;
    }

    if (name == "expect_telemetry_consent") {
      if (!detail::exact_args(cmd, 1,
                              "expect_telemetry_consent unset|allowed|denied"))
        return;
      if (!telemetry_consent_from_name(cmd.arg(0))) {
        cmd.fail("Usage: expect_telemetry_consent unset|allowed|denied");
        return;
      }
      const std::string got(telemetry_consent_name(telemetry::consent()));
      cmd.expect(got == cmd.arg(0),
                 std::format("expect_telemetry_consent: consent is {}, "
                             "expected {}",
                             got, cmd.arg(0)));
      return;
    }

    if (name == "expect_telemetry_queued" ||
        name == "expect_telemetry_batches") {
      if (!detail::exact_args(cmd, 1, name + " <count>")) return;
      std::int64_t want = 0;
      if (!detail::count_arg(cmd, 0, want)) return;
      const bool queued = name == "expect_telemetry_queued";
      detail::expect_count(
          cmd, queued ? "queued events" : "captured batches",
          static_cast<std::int64_t>(queued ? telemetry::status().queued
                                           : capture().batches.size()),
          want);
      return;
    }

    if (name == "expect_telemetry_counter") {
      if (!detail::exact_args(
              cmd, 2,
              "expect_telemetry_counter "
              "queued|sent_batches|sent_events|dropped|refused|failures "
              "<count>"))
        return;
      std::int64_t want = 0;
      if (!detail::count_arg(cmd, 1, want)) return;
      const auto status = telemetry::status();
      std::int64_t got = -1;
      if (cmd.arg(0) == "queued")
        got = static_cast<std::int64_t>(status.queued);
      else if (cmd.arg(0) == "sent_batches")
        got = static_cast<std::int64_t>(status.sent_batches);
      else if (cmd.arg(0) == "sent_events")
        got = static_cast<std::int64_t>(status.sent_events);
      else if (cmd.arg(0) == "dropped")
        got = static_cast<std::int64_t>(status.dropped_events);
      else if (cmd.arg(0) == "refused")
        got = static_cast<std::int64_t>(status.refused_events);
      else if (cmd.arg(0) == "failures")
        got = status.consecutive_failures;
      if (got < 0) {
        cmd.fail(std::format("expect_telemetry_counter: unknown counter '{}'",
                             cmd.arg(0)));
        return;
      }
      detail::expect_count(cmd, cmd.arg(0), got, want);
      return;
    }

    if (name == "expect_telemetry_queued_event" ||
        name == "expect_telemetry_no_queued_event" ||
        name == "expect_telemetry_sent_event") {
      if (!detail::exact_args(cmd, 1, name + " <event>")) return;
      const auto names = telemetry::queued_event_names();
      const bool queued =
          std::find(names.begin(), names.end(), cmd.arg(0)) != names.end();
      if (name == "expect_telemetry_sent_event")
        cmd.expect(sent_event_count(cmd.arg(0)) > 0,
                   std::format("expect_telemetry_sent_event: '{}' isn't in "
                               "any captured batch",
                               cmd.arg(0)));
      else if (name == "expect_telemetry_queued_event")
        cmd.expect(queued,
                   std::format("expect_telemetry_queued_event: '{}' isn't "
                               "queued",
                               cmd.arg(0)));
      else
        cmd.expect(!queued,
                   std::format("expect_telemetry_no_queued_event: '{}' is "
                               "still queued",
                               cmd.arg(0)));
      return;
    }

    if (name == "expect_telemetry_sent_count") {
      if (!detail::exact_args(cmd, 2,
                              "expect_telemetry_sent_count <event> <count>"))
        return;
      std::int64_t want = 0;
      if (!detail::count_arg(cmd, 1, want)) return;
      detail::expect_count(
          cmd, "captured events",
          static_cast<std::int64_t>(sent_event_count(cmd.arg(0))), want);
      return;
    }

    if (name == "expect_telemetry_install_id" ||
        name == "expect_telemetry_endpoint") {
      const bool identity = name == "expect_telemetry_install_id";
      if (!detail::exact_args(
              cmd, 1,
              identity ? "expect_telemetry_install_id present|absent"
                       : "expect_telemetry_endpoint configured|none"))
        return;
      const std::string got =
          identity ? (telemetry::status().install_id_present ? "present"
                                                              : "absent")
                   : (telemetry::status().endpoint_configured ? "configured"
                                                               : "none");
      const bool known =
          identity ? (cmd.arg(0) == "present" || cmd.arg(0) == "absent")
                   : (cmd.arg(0) == "configured" || cmd.arg(0) == "none");
      if (!known) {
        cmd.fail(std::format("{}: unknown expectation '{}'", name,
                             cmd.arg(0)));
        return;
      }
      cmd.expect(got == cmd.arg(0),
                 std::format("{}: it is {}, expected {}", name, got,
                             cmd.arg(0)));
      return;
    }
  }
};

inline void register_telemetry_commands(SystemManager &sm) {
  sm.register_update_system(std::make_unique<HandleTelemetryCommands>());
}

}  // namespace telemetry_commands
}  // namespace testing
}  // namespace afterhours

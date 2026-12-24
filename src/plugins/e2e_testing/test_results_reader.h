// Checking a results file against its own manifest.
//
// Separate from test_results.h because reading JSON pulls in yyjson, and a
// game that only writes results shouldn't pay for a parser. Targets that
// include this must also compile vendor/yyjson/yyjson.c as C, the same deal
// as plugins/json.h.
#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "../json.h"
#include "test_results.h"

namespace afterhours {
namespace testing {

struct TestResultsCheck {
    // Reasons this file can't be taken as a complete run. A failing test
    // isn't one of them: that's a result, and `success` already says so.
    std::vector<std::string> problems;
    bool success = false;
    bool complete = false;

    bool ok() const { return problems.empty(); }
};

// What a reader can tell without trusting the writer: the bytes parse at
// all, the manifest is a version this reader knows, every manifest id has
// exactly one result and no result names an id discovery never found, the
// counts and the success/complete flags agree with the results under them,
// skips carry reasons, and the run happened in the mode that was asked for.
// A truncated file fails the parse; a file that was written whole but lost
// tests along the way fails the id check, which is the case a bare list of
// scripts could never catch.
inline TestResultsCheck check_test_results_json(std::string_view text) {
    TestResultsCheck check;
    // Const from here on: the mutable operator[] would insert the keys
    // this reader is checking for.
    std::optional<Json> parsed;
    try {
        parsed = Json::parse(text);
    } catch (const std::exception &error) {
        check.problems.push_back(std::string("results don't parse as JSON: ") +
                                 error.what());
        return check;
    }
    const Json &root = *parsed;
    if (!root.is_object()) {
        check.problems.push_back("results aren't a JSON object");
        return check;
    }

    const auto string_at = [](const Json &object, std::string_view key) {
        const Json value = object[key];
        return value.is_string() ? value.get<std::string>() : std::string{};
    };
    const auto problem = [&](std::string text_) {
        check.problems.push_back(std::move(text_));
    };

    const Json manifest = root["manifest"];
    if (!manifest.is_object()) {
        problem("no discovery manifest, so there's no way to tell what was "
                "supposed to run");
        return check;
    }
    const Json version = manifest["version"];
    if (!version.is_number_integer() ||
        version.get<int>() != kTestManifestVersion) {
        problem(std::format("manifest version {} isn't {}",
                            version.is_number() ? std::to_string(version.get<int>())
                                                : std::string("missing"),
                            kTestManifestVersion));
        return check;
    }
    const std::string requested = string_at(manifest, "requested_mode");
    const std::string actual = string_at(manifest, "actual_mode");
    const auto known = [](const std::string &mode) {
        return !mode.empty() && mode != "unknown";
    };
    if (known(requested) && known(actual) && requested != actual)
        problem(std::format("requested {} mode, ran in {} mode", requested,
                            actual));

    const Json declared = manifest["tests"];
    const Json scripts = root["scripts"];
    if (!declared.is_array() || !scripts.is_array()) {
        problem("manifest tests or scripts isn't an array");
        return check;
    }
    if (declared.size() == 0)
        problem("no tests were discovered");

    std::set<std::string> manifest_ids;
    for (const Json &test : declared.array_values()) {
        const std::string id = string_at(test, "id");
        if (id.empty())
            problem("a manifest test has no id");
        else if (!manifest_ids.insert(id).second)
            problem(std::format("manifest id '{}' appears twice", id));
    }

    std::map<std::string, int> counted;
    std::set<std::string> result_ids;
    bool any_red = false;
    for (const Json &script : scripts.array_values()) {
        const std::string id = string_at(script, "id");
        const std::string status = string_at(script, "status");
        if (id.empty()) {
            problem("a result has no id");
            continue;
        }
        if (!result_ids.insert(id).second)
            problem(std::format("result id '{}' appears twice", id));
        if (!manifest_ids.contains(id))
            problem(std::format(
                "result '{}' isn't in the manifest; discovery never found it",
                id));
        const bool known_status =
            status == "pass" || status == "fail" || status == "error" ||
            status == "timeout" || status == "skip" || status == "not_run";
        if (!known_status) {
            problem(std::format("result '{}' has unknown status '{}'", id,
                                status));
            continue;
        }
        counted[status]++;
        any_red = any_red || status == "fail" || status == "error" ||
                  status == "timeout";
        if (status == "skip" && string_at(script, "skip_reason").empty())
            problem(std::format("skipped test '{}' gives no reason", id));
        const Json passed = script["passed"];
        if (passed.is_boolean() && passed.get<bool>() != (status == "pass"))
            problem(std::format("result '{}' says passed={} for status '{}'",
                                id, passed.get<bool>(), status));
    }
    for (const std::string &id : manifest_ids)
        if (!result_ids.contains(id))
            problem(std::format(
                "manifest test '{}' has no result; the run is truncated or "
                "the results lost it",
                id));

    const Json run_errors = root["run_errors"];
    const bool has_run_errors = run_errors.is_array() && run_errors.size() > 0;
    if (run_errors.is_array())
        for (const Json &error : run_errors.array_values())
            if (error.is_string())
                problem("run error: " + error.get<std::string>());

    check.complete = root["complete"].is_boolean() &&
                     root["complete"].get<bool>();
    if (!check.complete)
        problem("the run didn't finish (\"complete\" isn't true)");
    else if (counted["not_run"] > 0)
        problem(std::format("\"complete\" is true with {} test(s) not run",
                            counted["not_run"]));

    const auto expect_count = [&](std::string_view key, int expected) {
        const Json value = root[key];
        if (!value.is_number_integer() || value.get<int>() != expected)
            problem(std::format("\"{}\" doesn't match the results (expected {})",
                                key, expected));
    };
    expect_count("run", static_cast<int>(declared.size()));
    expect_count("passed", counted["pass"]);
    expect_count("failed", counted["fail"] + counted["error"] +
                               counted["timeout"]);
    expect_count("skipped", counted["skip"]);
    expect_count("not_run", counted["not_run"]);

    check.success =
        root["success"].is_boolean() && root["success"].get<bool>();
    const bool should_succeed = check.complete && declared.size() > 0 &&
                                !has_run_errors && !any_red &&
                                counted["not_run"] == 0 &&
                                !(known(requested) && known(actual) &&
                                  requested != actual);
    if (check.success != should_succeed)
        problem(std::format("\"success\" is {} but the results say {}",
                                check.success, should_succeed));
    return check;
}

}  // namespace testing
}  // namespace afterhours

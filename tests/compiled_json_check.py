#!/usr/bin/env python3
"""Parse, save and serve the same JSON compiled and header-only.

json_test, the settings tests and mcp_server_test are where the value
type, the comment-preserving save and the protocol are tested. This is
where the move is: yyjson behind opaque pointers, an iterator that
holds yyjson's cursor fields rather than its struct, and yyjson.c in
the same group as the bodies that call it. So one game is built through
tools/afterhours_lib.mk naming core and files, exercises JSON, settings
with comments in the file, and MCP, and the same source header-only
with the yyjson.c a consumer always compiled has to answer byte for
byte.

Erase gets first, middle and last, in an array and an object, because
the iterator is the one place this move rewrote something rather than
carrying it: yyjson's next() answers null at the end while its cursor
still names the last value, and remove() is written against that.

    python3 tests/compiled_json_check.py [--cxx clang++]
        [--brew-include /opt/homebrew/include]
"""

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

MAIN = r'''
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "src/plugins/mcp_server.h"
#include "src/plugins/settings.h"

using namespace afterhours;
namespace fs = std::filesystem;

enum class Mode { Off = 4, On = 9 };

struct Data {
  int volume = 50;
  std::string name = "hi";
  bool muted = false;
  static Data from_json(const json &j) {
    Data d;
    d.volume = j.value("volume", 50);
    d.name = j.value("name", std::string("hi"));
    d.muted = j.value("muted", false);
    return d;
  }
  json to_json() const {
    return {{"volume", volume}, {"name", name}, {"muted", muted}};
  }
  std::string to_string() const { return name + ":" + std::to_string(volume); }
  static Data from_string(const std::string &text) {
    Data d;
    d.name = text;
    return d;
  }
};

void show(const char *what, const Json &value) {
  std::printf("%s %s\n", what, value.dump().c_str());
}

int main() {
  std::error_code ec;
  fs::remove_all("data", ec);
  fs::create_directories("data");

  Json parsed = Json::parse(
      R"({"name":"afterhours","volume":42,"muted":false,"ratio":0.5,)"
      R"("tags":["a","b"],"window":{"w":1280,"h":720},"a":1,"a":2})");
  std::printf("parsed type=%d/%s size=%zu name=%s volume=%d ratio=%.2f "
              "muted=%d tags=%zu duplicate=%d contains=%d%d empty=%d "
              "raw=%d%d\n",
              static_cast<int>(parsed.type()), parsed.type_name().c_str(),
              parsed.size(), parsed["name"].get<std::string>().c_str(),
              parsed.value("volume", 0), parsed["ratio"].get<double>(),
              parsed["muted"].get<bool>(), parsed["tags"].size(),
              parsed["a"].get<int>(), parsed.contains("window"),
              parsed.contains("nope"), parsed.empty(),
              parsed.raw_document() != nullptr,
              parsed.raw_value() != nullptr);
  show("parsed", parsed);
  std::printf("pretty\n%s\ntabs\n%s\nwide\n%s\n",
              parsed["window"].dump(2).c_str(),
              parsed["window"].dump(1, '\t').c_str(),
              parsed["window"].dump(8).c_str());

  // Every scalar door in and out, including the unsigned value that
  // does not fit in the signed one.
  Json big(18446744073709551615ull);
  Json negative(-7);
  Json real(2.5);
  Json text("words");
  std::printf("scalars big=%llu/%d%d negative=%lld/%d real=%.2f/%d "
              "as_int=%d enum=%d view=%.*s cstr=%s null=%d%d\n",
              static_cast<unsigned long long>(big.get<uint64_t>()),
              big.is_number_unsigned(), big.is_number_integer(),
              static_cast<long long>(negative.get<int64_t>()),
              negative.is_number_unsigned(), real.get<double>(),
              real.is_number_float(), real.get<int>(),
              static_cast<int>(Json(Mode::On).get<Mode>()),
              static_cast<int>(text.get<std::string_view>().size()),
              text.get<std::string_view>().data(), text.get<const char *>(),
              Json().is_null(), Json(nullptr).empty());

  Json built = {{"name", "hi"}, {"count", 3}, {"items", {1, 2, 3}}};
  built["count"] = 4;
  built["new"] = Json::array({"x", "y"});
  built["ids"] = std::vector<int>{4, 5};
  built["counts"] = std::map<std::string, int>{{"n", 6}};
  Json shared = built;
  shared["count"] = 9;
  Json independent = built.clone();
  independent["count"] = 1;
  Json grown = Json::array({1});
  grown[3] = 7;
  Json merged = Json::object();
  merged.update(built);
  std::printf("built shared=%d clone=%d merged=%d unordered=%s\n",
              built["count"].get<int>(), independent["count"].get<int>(),
              merged == built,
              Json(std::unordered_map<std::string, std::string>{
                       {"name", "yyjson"}})["name"]
                  .get<std::string>()
                  .c_str());
  show("built", built);
  show("grown", grown);
  show("vector", Json(std::vector<std::vector<std::string>>{{"a"}, {"b", "c"}}));
  std::printf("get vector=%zu map=%d\n",
              Json::array({1, 2, 3}).get<std::vector<int>>().size(),
              built["counts"].get<std::map<std::string, int>>()["n"]);

  Json move_source = Json::parse(R"({"value":7})");
  Json moved = std::move(move_source);
  std::printf("moved=%d from=%d/%s\n", moved["value"].get<int>(),
              move_source.is_null(), move_source.dump().c_str());
  move_source["reused"] = true;
  show("reused", move_source);

  // Iterators, and erase at both ends and in the middle.
  Json object = Json::parse(R"({"a":1,"b":2,"c":3,"d":4})");
  std::printf("object keys");
  for (auto it = object.begin(); it != object.end(); ++it)
    std::printf(" %s=%d", it.key().c_str(), it.value().get<int>());
  std::printf("\n");
  auto after_first = object.erase(object.begin());
  std::printf("erase first -> %s ", after_first.key().c_str());
  show("object", object);
  auto after_middle = object.erase(object.find("c"));
  std::printf("erase middle -> %s ", after_middle.key().c_str());
  show("object", object);
  auto after_last = object.erase(object.find("d"));
  std::printf("erase last -> end=%d ", after_last == object.end());
  show("object", object);

  Json array = Json::array({1, 2, 3, 4, 5});
  std::printf("array values");
  for (const Json &value : array)
    std::printf(" %d", value.get<int>());
  std::printf("\n");
  auto array_it = array.erase(array.begin());
  std::printf("erase first -> %d ", (*array_it).get<int>());
  show("array", array);
  ++array_it;
  array_it = array.erase(array_it);
  std::printf("erase middle -> %d ", (*array_it).get<int>());
  show("array", array);
  ++array_it;
  array_it = array.erase(array_it);
  std::printf("erase last -> end=%d ", array_it == array.end());
  show("array", array);
  std::printf("items=%zu values=%zu find=%d\n", object.items().size(),
              array.array_values().size(),
              object.find("nope") == object.end());

  // Errors are errors, in both spellings.
  int threw = 0;
  try { (void)Json::parse("{ /* nope */ \"a\": 1, }"); } catch (const JsonError &) { threw++; }
  try { (void)parsed.at("nope"); } catch (const std::out_of_range &) { threw++; }
  try { (void)parsed["name"].get<int>(); } catch (const JsonError &) { threw++; }
  try { (void)array.erase(object.begin()); } catch (const std::out_of_range &) { threw++; }
  JsonParseOptions tolerant;
  tolerant.allow_comments = true;
  tolerant.allow_trailing_commas = true;
  std::printf("threw=%d tolerant=%d quiet=%d\n", threw,
              Json::parse("{ /* yes */ \"a\": 1, }", tolerant)["a"].get<int>(),
              Json::parse("rubbish", nullptr, false).is_null());

  std::stringstream streamed;
  streamed << parsed["window"];
  Json back;
  streamed >> back;
  std::stringstream input(R"({"from":"a stream"})");
  std::printf("streams back=%d parsed=%s range=%d\n", back == parsed["window"],
              Json::parse(input)["from"].get<std::string>().c_str(),
              Json::parse("[1,2]", &"[1,2]"[5], nullptr).size() == 2);

  // Settings, with the player's comments in the file.
  const fs::path path = "data/settings.json";
  {
    std::ofstream out(path);
    out << "// user settings -- do not lose me\n{\n  // loudness\n"
           "  \"volume\": 50,\n  \"name\": \"hi\",   /* inline */\n"
           "  \"muted\": false,\n}\n";
  }
  settings::ProvidesSettings<Data> provider{Data{}, "settings.json"};
  std::printf("settings load=%d volume=%d name=%s\n",
              settings::load_from_json(&provider, path),
              provider.data.volume, provider.data.name.c_str());
  provider.data.volume = 80;
  std::printf("settings save=%d\n", settings::save_to_json(&provider, path));
  {
    std::ifstream in(path);
    std::printf("--- settings file ---\n%s--- end ---\n",
                std::string(std::istreambuf_iterator<char>(in),
                            std::istreambuf_iterator<char>())
                    .c_str());
  }
  {
    std::ofstream out(path);
    out << "{ \"volume\": oops,, }\n";
  }
  provider.data.volume = 7;
  std::printf("settings invalid=%d kept=%d\n",
              settings::load_from_json(&provider, path),
              provider.data.volume);
  settings::ProvidesSettings<Data> raw{Data{}, "settings.txt"};
  raw.data.name = "raw";
  raw.data.volume = 3;
  std::printf("raw save=%d load=%d name=%s\n",
              settings::save_to_raw_string(&raw, "data/settings.txt"),
              settings::load_from_raw_string(&raw, "data/settings.txt"),
              raw.data.name.c_str());

  // MCP, which is JSON all the way down and no ECS at all.
  Json tools = mcp::detail::get_tools_list();
  Json response = mcp::detail::handle_request(Json::parse(
      R"({"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"ping","arguments":{}}})"));
  Json init = mcp::detail::handle_request(
      Json::parse(R"({"jsonrpc":"2.0","id":1,"method":"initialize"})"));
  std::printf("mcp tools=%zu ping=%s server=%s\n", tools.size(),
              response["result"]["content"][0]["text"]
                  .get<std::string>()
                  .c_str(),
              init["result"]["serverInfo"]["name"].get<std::string>().c_str());
  show("mcp response", response);
  std::printf("sizeof json %zu iterator %zu settings %zu\n", sizeof(Json),
              sizeof(Json::iterator),
              sizeof(settings::ProvidesSettings<Data>));
  return 0;
}
'''

CONFIG = """
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_ENABLE_MCP
#define AFTERHOURS_SETTINGS_OUTPUT_JSON
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 34
"""

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_COMMON_FLAGS := -I$(AH_ROOT) -isystem $(AH_ROOT)/vendor -isystem {brew} -DFMT_HEADER_ONLY
AH_LIB_GROUPS := core files
CXX := {cxx}
CC := {cc}
all: game
include $(AH_ROOT)/tools/afterhours_lib.mk
game.o: main.cpp
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@
game: game.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)
\t$(CXX) $^ -o $@
-include game.o.d
"""

PROBE = '''
#include <string>
#include "src/plugins/json.h"
std::string round_trip(const std::string &text) {
  return afterhours::Json::parse(text).dump(2);
}
'''


def check(ok, what, detail=""):
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok:
        failures.append(what)
        if detail:
            print(detail[-6000:])


def run(args, cwd=None):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True)


def symbols(obj):
    undefined, defined = set(), set()
    for line in run(["nm", str(obj)]).stdout.splitlines():
        parts = line.split()
        if len(parts) < 2:
            continue
        kind, name = parts[-2], parts[-1]
        (undefined if kind == "U" else defined).add(name)
    return undefined, defined


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
    parser.add_argument("--brew-include", default="/opt/homebrew/include")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="afterhours-json-") as tmp:
        work = Path(tmp)
        (work / "main.cpp").write_text(MAIN)
        (work / "afterhours_config.h").write_text(CONFIG)
        (work / "Makefile").write_text(MAKEFILE.format(
            root=ROOT, cxx=args.cxx, cc=args.cc, brew=args.brew_include))

        built = run(["make", "-j2"], cwd=work)
        check(built.returncode == 0,
              "the glue builds core and files, and the game links",
              built.stdout + built.stderr)
        if built.returncode != 0:
            return 1
        members = run(["ar", "t",
                       str(work / "build/afterhours/libafterhours.a")]).stdout
        print(f"    archive: {' '.join(members.split())}")
        check(all(name in members for name in
                  ("json.cpp.o", "settings_json_preserve.cpp.o", "yyjson.c.o")),
              "yyjson.c is in the same group as the bodies that call it",
              members)
        yyjson_lines = [line for line in built.stdout.splitlines()
                        if "yyjson.c.o" in line and " -c " in line]
        check(len(yyjson_lines) == 1 and "-std=c99" in yyjson_lines[0],
              "and it is compiled as C", built.stdout)
        again = run(["make", "-j2"], cwd=work)
        check(again.returncode == 0 and " -c " not in again.stdout,
              "a second make compiles nothing",
              again.stdout + again.stderr)

        common = [args.cxx, "-std=c++20", "-O0", "-g", "-I", str(ROOT),
                  "-isystem", str(ROOT / "vendor"),
                  "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
                  "-I", str(work),
                  '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
        plain_obj = run(common + ["-c", str(work / "main.cpp"),
                                  "-o", str(work / "plain.o")])
        yyjson = run([args.cc, "-std=c99", "-O0", "-c",
                      str(ROOT / "vendor/yyjson/yyjson.c"),
                      "-o", str(work / "yyjson.o")])
        ok = plain_obj.returncode == 0 and yyjson.returncode == 0
        plain_exe = run([args.cxx, str(work / "plain.o"),
                         str(work / "yyjson.o"),
                         "-o", str(work / "game_header_only")]) if ok else None
        check(ok and plain_exe.returncode == 0,
              "the same source builds header-only with yyjson.c, as before",
              plain_obj.stderr + yyjson.stderr +
              (plain_exe.stderr if plain_exe else ""))
        if not ok or plain_exe.returncode != 0:
            return 1

        compiled = run([str(work / "game")], cwd=work)
        plain = run([str(work / "game_header_only")], cwd=work)
        check(compiled.returncode == 0 and plain.returncode == 0 and
              compiled.stdout == plain.stdout and
              "sizeof json" in compiled.stdout,
              "compiled and header-only answer byte for byte the same",
              compiled.stdout + "---\n" + plain.stdout + compiled.stderr[-2000:])
        check("// user settings -- do not lose me" in compiled.stdout and
              '"volume": 80' in compiled.stdout and
              "mcp tools=" in compiled.stdout and
              "ping=pong" in compiled.stdout and
              "erase last -> end=1" in compiled.stdout,
              "the comments, the protocol and the last erase all landed",
              compiled.stdout)
        print("".join("    " + line
                      for line in compiled.stdout.splitlines(True)))

        undefined, defined = symbols(work / "game.o")
        _, plain_defined = symbols(work / "plain.o")
        bodies = ("4Json4dump", "4Json10parse_impl", "8iterator7advance",
                  "17settings_preserve6splice", "4Json5erase")
        check(all(any(b in n for n in undefined) for b in bodies) and
              not any(b in n for b in bodies for n in defined
                      if not n.startswith("l_")),
              "the compiled game object references the bodies, defines none",
              "\n".join(sorted(n for n in defined if "Json" in n))[:3000])
        check(any(b in n for b in bodies for n in plain_defined),
              "the header-only object still carries them")

        (work / "probe.cpp").write_text(PROBE)
        probe = run([args.cxx, "-std=c++20", "-O0", "-DAH_COMPILED=1",
                     "-I", str(ROOT), "-isystem", str(ROOT / "vendor"),
                     "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
                     "-I", str(work),
                     '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"',
                     "-MD", "-MF", str(work / "probe.d"),
                     "-c", str(work / "probe.cpp"),
                     "-o", str(work / "probe.o")])
        deps = (work / "probe.d").read_text() if probe.returncode == 0 else ""
        # Exact basenames: <iosfwd> is forward declarations for the
        # stream overloads, and its headers say sstream in their names.
        names = {Path(token).name for token in deps.replace("\\", " ").split()}
        gone = ("yyjson.h", "json_impl.h", "settings_json_preserve_impl.h",
                "sstream", "istream", "ostream")
        check(probe.returncode == 0 and not any(g in names for g in gone),
              "a compiled JSON unit parses no yyjson and no streams",
              probe.stderr + "\n".join(g for g in gone if g in names))

    if failures:
        print(f"compiled json: {len(failures)} failure(s)")
        return 1
    print("compiled json: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#pragma once

// Keeping a player's comments when settings are saved back over the file
// they edited. The scanner is declared here and compiled with the JSON
// bodies it works on; settings.h's own load and save stay templates,
// because they are written in a game's settings type.

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "../config.h"
#include "json.h"

namespace afterhours::settings_preserve {
using Json = ::afterhours::Json;

void skip_ws_comments(const std::string &s, size_t &i);

size_t scan_string(const std::string &s, size_t i);

std::string decode_key(const std::string &s, size_t b, size_t e);

size_t scan_value(const std::string &s, size_t i);

struct Member { std::string key; size_t ks, vs, ve; };
struct ObjInfo { std::vector<Member> members; size_t close = 0; bool ok = false; };

ObjInfo parse_object(const std::string &s, size_t start);

std::vector<std::pair<size_t, size_t>> array_elems(const std::string &s, size_t start);

Json parse_tolerant(const std::string &text);

struct Edit { size_t b, e; std::string text; };

void collect(const std::string &s, const Json &oldj, const Json &newj,
             size_t vs, size_t ve, std::vector<Edit> &edits);

// Returns spliced text, or empty on failure (caller falls back to dump).
std::string splice(const std::string &original, const Json &newj);

} // namespace afterhours::settings_preserve

#ifndef AH_COMPILED
#include "settings_json_preserve_impl.h"
#endif

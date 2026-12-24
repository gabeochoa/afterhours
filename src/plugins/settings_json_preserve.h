#pragma once

// Scanner compiled; load/save templates stay in settings.h.

#include <string>

#include "../config.h"
#include "json.h"

namespace afterhours::settings_preserve {
using Json = ::afterhours::Json;

Json parse_tolerant(const std::string &text);

// Returns spliced text, or empty on failure (caller falls back to dump).
std::string splice(const std::string &original, const Json &newj);

} // namespace afterhours::settings_preserve

#ifndef AH_COMPILED
#include "settings_json_preserve_impl.h"
#endif

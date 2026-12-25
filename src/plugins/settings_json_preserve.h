#pragma once


#include <string>

#include "../config.h"
#include "json.h"

namespace afterhours::settings_preserve {
using Json = ::afterhours::Json;

Json parse_tolerant(const std::string &text);

// Empty on failure; caller dumps.
std::string splice(const std::string &original, const Json &newj);

}

#ifndef AH_COMPILED
#include "settings_json_preserve_impl.h"
#endif

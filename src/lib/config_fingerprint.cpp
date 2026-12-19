// The library half of the config fingerprint: the one definition of the
// sentinel for the config this archive was built with.
//
// This is a library translation unit, not a module with an impl header,
// because there is no header-only version of it to keep. It is also the
// one unit every compiled build includes, whatever module groups it
// picked, so the check cannot be left out by picking fewer groups.

#include "../config.h"

#ifndef AH_COMPILED
#error "src/lib/config_fingerprint.cpp is part of the static library; compile it with AH_COMPILED (see docs/compiled_mode.md)"
#endif

#include "../config_fingerprint.h"

namespace afterhours::detail {

// clang-format off
int AFTERHOURS_config_fingerprint__link_libafterhours_built_with_exactly_this_config(current_config_fingerprint *) {
  return 0;
}
// clang-format on

} // namespace afterhours::detail

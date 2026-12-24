// Library half: sentinel definition, in every compiled build.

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

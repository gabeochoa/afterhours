// The second translation unit of consumer_warnings_test: same public
// headers, compiled the same strict way, linked together.
#include <afterhours/src/plugins/animation/track.h>
#include <afterhours/src/plugins/color.h>
#include <afterhours/src/plugins/texture_manager.h>

const void *consumer_warnings_other_red() {
  return &afterhours::colors::red;
}

const void *consumer_warnings_other_darken() {
  return reinterpret_cast<const void *>(&afterhours::colors::darken);
}

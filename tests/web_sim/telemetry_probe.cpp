// A second translation unit that includes telemetry.h on the web path.
// C-213 was exactly this file's absence in a game: non-inline
// EMSCRIPTEN_KEEPALIVE hooks in a header gave wasm-ld one copy per TU.
#define AFTER_HOURS_USE_NONE 1
#include <afterhours/src/plugins/telemetry.h>

void telemetry_probe_pagehide() { afterhours_telemetry_pagehide_hook(); }
void telemetry_probe_visibility() { afterhours_telemetry_visibility_hook(); }
void telemetry_probe_pageshow() { afterhours_telemetry_pageshow_hook(); }

// Second web TU (C-213: non-inline hooks gave wasm-ld a copy per TU).
#define AFTER_HOURS_USE_NONE 1
#include <afterhours/src/plugins/telemetry.h>

void telemetry_probe_pagehide() { afterhours_telemetry_pagehide_hook(); }
void telemetry_probe_visibility() { afterhours_telemetry_visibility_hook(); }
void telemetry_probe_pageshow() { afterhours_telemetry_pageshow_hook(); }

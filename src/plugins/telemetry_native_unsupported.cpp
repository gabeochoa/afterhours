// The honest answer on platforms without a native unit here (Linux, the
// web, consoles): there isn't one, so a game passes its own
// TelemetryTransport or events stay spooled. Compile this instead of the
// macOS or Windows unit, never alongside either.

#include "telemetry_transport.h"

namespace afterhours {

std::unique_ptr<TelemetryTransport> make_native_telemetry_transport() {
  return nullptr;
}

}  // namespace afterhours

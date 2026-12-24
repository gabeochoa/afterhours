// No native unit here: pass a TelemetryTransport or events stay spooled.

#include "telemetry_transport.h"

namespace afterhours {

std::unique_ptr<TelemetryTransport> make_native_telemetry_transport() {
  return nullptr;
}

}  // namespace afterhours

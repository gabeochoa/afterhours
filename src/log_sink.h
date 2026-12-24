#pragma once

// Include before a replacement logger; forward each formatted line here.
inline void (*log_sink_fn)(const char *level, const char *message) = nullptr;

namespace afterhours {

inline void forward_to_log_sink(const char *level, const char *message) {
  if (log_sink_fn)
    log_sink_fn(level, message);
}

} // namespace afterhours

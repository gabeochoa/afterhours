#pragma once

// Somewhere else for the log to go, in a header small enough to include
// first.
//
// log_file.h is the sink in the box and the crash handler chains its tail
// through the same pointer, so whatever reaches the sink reaches both.
// The default logger forwards every line it prints. A host that replaced
// the logging macros had no way to say the same, because its logger has to
// be defined before any afterhours header and the sink pointer lived in
// logging.h, below the point where the host needed its name. Toss bridged
// that gap with forward declarations and a clang-format-off block, which is
// a lot of ceremony for one function pointer, and the README told hosts to
// forward their logs themselves without giving them anything to forward
// to.
//
// So: include this before your own logger and hand it each formatted line.
//
//   #define AFTER_HOURS_REPLACE_LOGGING
//   #include <afterhours/src/log_sink.h>
//   // in your one logging function, after formatting:
//   afterhours::forward_to_log_sink("[INFO]", text.c_str());
//
// That's the whole hook. Lines logged before log_file::open() buffer and
// replay the way default-path lines do, and a crash report carries the
// recent ones, because both consumers read this pointer rather than asking
// which logger produced the line.

inline void (*log_sink_fn)(const char *level, const char *message) = nullptr;

namespace afterhours {

// Null-safe on purpose. A host logger shouldn't have to know whether
// anything has claimed the sink yet, and at static-init time it usually
// can't know.
inline void forward_to_log_sink(const char *level, const char *message) {
  if (log_sink_fn)
    log_sink_fn(level, message);
}

} // namespace afterhours

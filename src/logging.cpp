// The default logger's sink, compiled once. See logging.h.
//
// Add this file to a target only with AFTER_HOURS_COMPILED_LOGGING defined
// for the whole target. Without the define every TU carries its own inline
// copy and this file has nothing to do; with it, this is where formatting,
// the stream, and the throttle map live. Lean and replaced logging have no
// sink to compile, so the file is empty there rather than a build error in a
// target that switches modes.

#if !defined(AFTER_HOURS_LEAN_LOGGING) &&                                      \
    !defined(AFTER_HOURS_REPLACE_LOGGING)
#define AFTER_HOURS_LOGGING_IMPLEMENTATION
#include "logging.h"
#endif

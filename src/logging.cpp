// Logger sink, once. Only with AFTER_HOURS_COMPILED_LOGGING target-wide.

#if !defined(AFTER_HOURS_LEAN_LOGGING) &&                                      \
    !defined(AFTER_HOURS_REPLACE_LOGGING)
#define AFTER_HOURS_LOGGING_IMPLEMENTATION
#include "logging.h"
#endif

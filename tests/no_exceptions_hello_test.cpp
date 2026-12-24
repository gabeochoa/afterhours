// Keeps theme_io exception blocker gone.

#include "lite_hello.h"

static_assert(AFTER_HOURS_EXCEPTIONS == 0,
              "no_exceptions_hello_test must be built with "
              "-fno-exceptions; see tests/Makefile");

int main() { return lite_hello::run("no-exceptions"); }

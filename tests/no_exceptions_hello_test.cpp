// A button, ui::setup, theme I/O in the include closure, and three real
// frames on the raylib backend: the audit found exactly one exception
// blocker in this translation unit, the try around std::stof in
// theme_io.h, and this is the binary that keeps it gone.
// docs/lite-profile.md has the scope.

#include "lite_hello.h"

static_assert(AFTER_HOURS_EXCEPTIONS == 0,
              "no_exceptions_hello_test must be built with "
              "-fno-exceptions; see tests/Makefile");

int main() { return lite_hello::run("no-exceptions"); }

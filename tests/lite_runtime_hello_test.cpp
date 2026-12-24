// Hello lite; .d is claim, running says it's a runtime.

#include "lite_hello.h"
#include "lite_runtime_check.h"

static_assert(AFTER_HOURS_EXCEPTIONS == 0 && AFTER_HOURS_RTTI == 0,
              "lite_runtime_hello_test must be built with -fno-exceptions "
              "-fno-rtti; see tests/Makefile");
static_assert(AFTER_HOURS_CHECKED_FORMAT == 1,
              "the lite hello is meant to be spelling its strings with the "
              "checked formatter");

int main() { return lite_hello::run("lite runtime"); }

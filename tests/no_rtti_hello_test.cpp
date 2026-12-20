// The same hello with RTTI off, and again with both flags: the audit
// found three RTTI roots in this translation unit, the system name, the
// animation type salt, and component ancestry, behind 74 diagnostics.
// docs/lite-profile.md has the scope.

#include "lite_hello.h"

static_assert(AFTER_HOURS_RTTI == 0,
              "no_rtti_hello_test must be built with -fno-rtti; see "
              "tests/Makefile");
#ifdef AFTERHOURS_TEST_BOTH_FLAGS
static_assert(AFTER_HOURS_EXCEPTIONS == 0,
              "the both-flags hello must also be built with "
              "-fno-exceptions; see tests/Makefile");
#endif

int main() {
#ifdef AFTERHOURS_TEST_BOTH_FLAGS
  return lite_hello::run("no-exceptions no-RTTI");
#else
  return lite_hello::run("no-RTTI");
#endif
}

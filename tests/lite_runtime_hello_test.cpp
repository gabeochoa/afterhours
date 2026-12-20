// The catalog hello in the lite runtime profile, with both flags off.
//
// A button, ui::setup_with_resolution, theme I/O and the files plugin in
// the include closure, and three headless raylib frames, compiled without
// a stream, filesystem, format library, magic_enum, or <chrono> header.
// The claim is the dependency file, which tests/Makefile hands to
// lite_runtime_dep_check.py before this binary is linked; running it says
// the profile is a runtime and not only a set of headers that parse.
// docs/lite-profile.md has the scope.

#include "lite_hello.h"
#include "lite_runtime_check.h"

static_assert(AFTER_HOURS_EXCEPTIONS == 0 && AFTER_HOURS_RTTI == 0,
              "lite_runtime_hello_test must be built with -fno-exceptions "
              "-fno-rtti; see tests/Makefile");
static_assert(AFTER_HOURS_CHECKED_FORMAT == 1,
              "the lite hello is meant to be spelling its strings with the "
              "checked formatter");

int main() { return lite_hello::run("lite runtime"); }

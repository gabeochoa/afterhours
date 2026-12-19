// ui_test_harness_e2e.h
// The UI test harness plus the e2e UI commands, for the tests that drive
// those commands. ui_commands.h pulls in the whole e2e stack and ui.h, so
// it is opt-in: a test that only builds and renders widgets includes
// ui_test_harness.h and does not parse any of it. Define
// AFTER_HOURS_ENABLE_E2E_TESTING before this header when the test also
// wants the input-injection hooks inside the library.
#pragma once

#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/ui_commands.h>

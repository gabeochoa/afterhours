// The non-template half of rendering. UI.
//
// Context and component configuration come first on purpose:
// rendering.h does not compile alone, because its templates name
// UIStylingDefaults and HasTextUnitMotion and its systems need a
// complete styling defaults, and component_config.h in turn needs the
// context. That is the include order ui.h has always used, said out
// loud in the one unit that cannot rely on a game file having done it.
// Making those headers self-contained is its own change; when it lands,
// these two lines go.

#include "../plugins/ui/context.h"
#include "../plugins/ui/component_config.h"
#include "../plugins/ui/rendering_impl.h"

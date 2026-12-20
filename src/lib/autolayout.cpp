// The autolayout solver. UI, not core, because a backend-only or ECS-only
// game never lays a widget out and should not have to build the UI headers
// to link a colour.

#include "../plugins/autolayout_impl.h"

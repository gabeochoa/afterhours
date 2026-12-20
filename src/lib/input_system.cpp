// The input backend arms and the trackpad pinch. Input, not UI, because
// a game polls keys and gamepads whether or not it draws a widget, and
// not core, because an ECS-only game should not build a backend to link.
//
// One C++ unit on every backend: the sokol arm reads the backend's input
// state through declarations, and only the sokol implementation unit a
// game already owns (SOKOL_IMPL) needs Objective-C++ on Apple.

#include "../plugins/input_system_impl.h"

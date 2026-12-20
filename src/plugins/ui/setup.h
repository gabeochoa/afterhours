#pragma once

// The header the one application file includes.
//
// Everything a screen gets from imm.h, plus the systems that lay it out,
// both renderers, app setup and the frame loop, and theme file I/O. This is
// the expensive TU in a game, and there should be one of it: screens that
// include this instead of imm.h parse the renderer and solver to build a
// button.
//
// ui.h keeps its old meaning for code that already includes it.

#include "imm.h"
#include "theme_io.h"
#include "utilities.h"

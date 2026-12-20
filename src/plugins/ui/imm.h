#pragma once

// The header a screen file includes.
//
// Components, config, context, init, hit geometry, and the immediate-mode
// widget families, grid and menu included. No renderer, no UI systems, no
// layout solver, no theme file I/O, and no files plugin: a screen describes
// widgets every frame and should not parse the machinery that lays them out
// and draws them. One application file includes setup.h for that.
//
// Text input, forms, colour swatches, curved text, and charts are their own
// headers, as they were under ui.h in practice: add the one a screen uses
// rather than paying for all of them on every screen.

#include "component_config.h"
#include "component_init.h"
#include "context.h"
#include "disclosure.h"
#include "grid.h"
#include "hit_geometry.h"
#include "imm_components.h"
#include "menu.h"
#include "prompt_bar.h"
#include "setting_row.h"
#include "tree_view.h"
#include "ui_decorators.h"

// The game half of the config fingerprint, compiled with the game's flags
// and linked as a plain object, never put in the archive.
//
// Every compiled-mode unit that includes developer.h already references the
// sentinel on its own, so a unit built with a rogue define fails by itself.
// This unit covers the game where no unit does: an ECS-only game that
// includes ah.h and nothing with host types in it still gets one reference,
// from the config its own build used. The glue adds it; a build that links
// the archive by hand should add it too.

#include "../config.h"

#ifndef AH_COMPILED
#error "src/lib/config_check.cpp is for compiled mode; compile it with AH_COMPILED (see docs/compiled_mode.md)"
#endif

#include "../developer.h"

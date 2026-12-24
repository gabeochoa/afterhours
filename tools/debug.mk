# AH_DEBUG=full|modules|line|none; full-debug files also skip the PCH.

AH_DEBUG_DEFAULT ?= full
AH_DEBUG ?= $(if $(CI),none,$(AH_DEBUG_DEFAULT))

ifeq ($(AH_DEBUG),full)
AH_DEBUG_FLAGS := -g
else ifeq ($(AH_DEBUG),modules)
AH_DEBUG_FLAGS := -gmodules
else ifeq ($(AH_DEBUG),line)
AH_DEBUG_FLAGS := -gline-tables-only
else ifeq ($(AH_DEBUG),none)
AH_DEBUG_FLAGS := -g0
else
$(error AH_DEBUG is "$(AH_DEBUG)"; use full, modules, line or none)
endif

# C has no PCH to put types in.
AH_C_DEBUG_FLAGS := $(if $(filter modules,$(AH_DEBUG)),-g,$(AH_DEBUG_FLAGS))

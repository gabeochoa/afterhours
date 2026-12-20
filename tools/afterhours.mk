# Compile-speed glue for a game: PCH, objects, dependencies, debug level,
# cache and the implementation objects, in one place.
#
#   AH_BACKEND   := raylib
#   AH_SRCS      := src/main.cpp src/hud.cpp       # full-UI PCH
#   AH_ECS_SRCS  := src/sim.cpp                    # ECS PCH
#   AH_NO_PCH_SRCS := src/stb_impl.cpp             # defines an implementation
#   AH_IMPL      := files settings yyjson
#   AH_DEBUG     := modules
#   AH_CACHE     := ccache
#   include vendor/afterhours/tools/afterhours.mk
#
#   game: $(AH_OBJECTS)
#   	$(CXX) $^ $(LDFLAGS) -o $@
#
# That is the whole contract. This file does not package, sign, bundle, zip
# for itch or build for the web: shared release scaffolding is separate work
# with different donors, and mixing the two is how every game ended up with a
# Makefile family nobody could change in one place. Linking stays the game's,
# because frameworks and raylib spellings are the game's to know.
#
# Knobs, all optional and all set before the include:
#   AH_BACKEND     raylib | sokol | none | psx          (raylib)
#   AH_SRCS        sources given the UI profile
#   AH_GRAPHICS_SRCS / AH_ECS_SRCS / AH_NO_PCH_SRCS
#   AH_IMPL        files settings yyjson file_watcher sokol
#                  (files, plus sokol on the sokol backend)
#   AH_BUILD_DIR   objects, depfiles and PCHs           (build/afterhours)
#   AH_DEBUG       full | modules | line | none          (full)
#   AH_CACHE       none | ccache                         (none)
#   AH_PCH         0 compiles everything plain           (1)
#   AH_OPT         optimisation flag                     (-O0)
#   AH_CXXFLAGS    replaces the default language and warning flags
#   AH_DEFINES     extra -D, on the command line where a PCH can see them
#   AH_INCLUDES    extra -I/-isystem
#   AH_PCH_BEFORE / AH_PCH_AFTER   config and harness headers for the PCH
#   AH_UNITY       off | ci | release                   (off)
#   AH_UNITY_SIZE  sources per unity group              (8)
#   AH_UNITY_EXCLUDE  sources that stay their own object, with their PCH
#   AH_LANGUAGE    c++ | objective-c++  (objective-c++ for sokol on macOS)
#   CXX, CC, PYTHON3, RAYLIB_PREFIX, BREW_PREFIX
#
# Sources are paths relative to the makefile that includes this, and objects
# mirror them, so src/a/x.cpp and src/b/x.cpp do not collide. Paths with
# spaces are not supported, here or anywhere else in these makefiles.
# Configuration belongs in AH_DEFINES or AH_PCH_BEFORE, not in a source file:
# a PCH has already parsed the headers, so the compile recipe checks each
# PCH source first and says which define would have been pre-empted. See
# docs/build-speed.md.

AH_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))..)
AH_TOOLS := $(AH_ROOT)/tools

AH_BACKEND ?= raylib
AH_BUILD_DIR ?= build/afterhours
AH_DEBUG ?= full
AH_CACHE ?= none
AH_PCH ?= 1
AH_UNITY ?= off
AH_UNITY_SIZE ?= 8
AH_UNITY_EXCLUDE ?=
AH_OPT ?= -O0
PYTHON3 ?= python3

# Make's built-in CXX is c++ and ?= will not replace a default, which is a
# quiet way to build a PCH with one compiler and use it with another.
ifeq ($(origin CXX),default)
CXX := clang++
endif
ifeq ($(origin CC),default)
CC := clang
endif

AH_UNAME := $(shell uname -s)
BREW_PREFIX ?= $(shell brew --prefix 2>/dev/null)
ifeq ($(strip $(BREW_PREFIX)),)
BREW_PREFIX := /opt/homebrew
endif
RAYLIB_PREFIX ?= $(shell brew --prefix raylib 2>/dev/null)
ifeq ($(strip $(RAYLIB_PREFIX)),)
RAYLIB_PREFIX := $(BREW_PREFIX)
endif

# $(and) is make 4; this tree still builds with the 3.81 macOS ships.
ifeq ($(AH_BACKEND),sokol)
ifeq ($(AH_UNAME),Darwin)
AH_LANGUAGE ?= objective-c++
endif
endif
AH_LANGUAGE ?= c++

ifeq ($(AH_BACKEND),raylib)
AH_BACKEND_DEFINE := -DAFTER_HOURS_USE_RAYLIB=
else ifeq ($(AH_BACKEND),sokol)
AH_BACKEND_DEFINE := -DAFTER_HOURS_USE_SOKOL=
else ifeq ($(AH_BACKEND),none)
AH_BACKEND_DEFINE := -DAFTER_HOURS_USE_NONE=
else ifeq ($(AH_BACKEND),psx)
AH_BACKEND_DEFINE := -DAFTER_HOURS_USE_PSX=
else
$(error AH_BACKEND is "$(AH_BACKEND)"; use raylib, sokol, none or psx)
endif

# Debug level is a profile with a stated trade, not a flag somebody remembers.
#   full     -g                  every type in every object
#   modules  -gmodules           types once, in the PCH; files without a PCH
#                                compile as full, which is what clang does
#                                with -gmodules and nothing to reference
#   line     -gline-tables-only  backtraces and profiling, no locals or types
#   none     -g0                 CI, where nobody attaches a debugger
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
# yyjson is C and has no PCH to put types in.
AH_C_DEBUG_FLAGS := $(if $(filter modules,$(AH_DEBUG)),-g,$(AH_DEBUG_FLAGS))

# ccache will not cache a translation unit that includes a PCH at all unless
# it is told to be sloppy about defines and time macros: measured with
# ccache 4.8, two calls, both "Could not use precompiled header". The
# include_file pair is the newly-created-header race, which explicit
# prerequisites and an atomically renamed PCH are what make safe here.
# hash_dir is left alone on purpose: turning it off shares objects across
# clones by putting the wrong working directory in their debug info.
AH_CXX := $(CXX)
AH_CC := $(CC)
ifeq ($(AH_CACHE),ccache)
AH_CXX := ccache $(CXX)
AH_CC := ccache $(CC)
CCACHE_SLOPPINESS ?= pch_defines,time_macros,include_file_mtime,include_file_ctime
CCACHE_BASEDIR ?= $(HOME)
export CCACHE_SLOPPINESS CCACHE_BASEDIR
else ifneq ($(AH_CACHE),none)
$(error AH_CACHE is "$(AH_CACHE)"; use none or ccache)
endif

# Unity groups are for clean builds. Five similar screens measured 33.0
# CPU-seconds serially and 6.7 in one group, and touching one of them then
# rebuilt 6.7 seconds instead of 5.8: a CI and release win with an edit-loop
# loss. The knob names the build that may have it rather than taking 1, so
# there is no spelling that turns it on for development by accident.
ifneq ($(filter-out off ci release,$(AH_UNITY)),)
$(error AH_UNITY is "$(AH_UNITY)"; use off, ci or release. Unity is a clean-build win and an edit-loop loss, so development is off)
endif

# Pin <afterhours/...> to this checkout whatever its directory is called. A
# bare -isystem on the parent silently picks up a sibling clone.
AH_INCLUDE_ROOT := $(abspath $(AH_BUILD_DIR))/.afh-include
$(shell mkdir -p $(AH_INCLUDE_ROOT) && ln -sfn $(AH_ROOT) $(AH_INCLUDE_ROOT)/afterhours)

AH_CXXFLAGS ?= -std=c++20 -Wall -Wextra
AH_COMPILE_FLAGS := $(AH_CXXFLAGS) $(AH_OPT) $(AH_DEBUG_FLAGS) \
    $(AH_BACKEND_DEFINE) -DFMT_HEADER_ONLY= $(AH_DEFINES) \
    -isystem $(AH_INCLUDE_ROOT) -isystem $(AH_ROOT)/vendor \
    -isystem $(BREW_PREFIX)/include $(AH_INCLUDES)
ifeq ($(AH_BACKEND),raylib)
AH_COMPILE_FLAGS += -I$(RAYLIB_PREFIX)/include
endif
AH_LANGUAGE_FLAG := $(if $(filter objective-c++,$(AH_LANGUAGE)),-x objective-c++)

# -MD, not -MMD: afterhours arrives through -isystem, and -MMD omits system
# headers by definition, so dependency tracking would cover nothing. This is
# the stale-object bug in at least two downstream web builds.
AH_DEPFLAGS = -MD -MP -MF $@.d

AH_IMPL ?= files $(if $(filter sokol,$(AH_BACKEND)),sokol)
AH_IMPL_OBJECTS := $(addprefix $(AH_BUILD_DIR)/impl/,$(addsuffix .o,$(AH_IMPL)))

ah_objects = $(addprefix $(AH_BUILD_DIR)/obj/,$(addsuffix .o,$(basename $(1))))

# One group list per profile, generated while the object lists are still
# being worked out: a changed source list is a changed group, and an
# unchanged group keeps its timestamp. Plain sources and implementation
# objects never join one. They are plain because they define an
# implementation, replace logging, or carry configuration a neighbour must
# not see, and unity is precisely neighbours seeing each other.
AH_UNITY_DIR := $(AH_BUILD_DIR)/unity
ah_unity = $(if $(strip $(2)),$(or $(shell $(PYTHON3) $(AH_TOOLS)/ah_unity.py \
    --out $(AH_UNITY_DIR) --profile $(1) --size $(AH_UNITY_SIZE) $(2)),\
    $(error tools/ah_unity.py produced no $(1) groups; its message is above)))
AH_UNITY_UI :=
AH_UNITY_GRAPHICS :=
AH_UNITY_ECS :=
ifneq ($(AH_UNITY),off)
AH_UNITY_UI := $(call ah_unity,ui,$(filter-out $(AH_UNITY_EXCLUDE),$(AH_SRCS)))
AH_UNITY_GRAPHICS := $(call ah_unity,graphics,$(filter-out $(AH_UNITY_EXCLUDE),$(AH_GRAPHICS_SRCS)))
AH_UNITY_ECS := $(call ah_unity,ecs,$(filter-out $(AH_UNITY_EXCLUDE),$(AH_ECS_SRCS)))
endif
# With unity off every source is loose. With it on, only the excluded are.
ah_loose = $(if $(filter off,$(AH_UNITY)),$(1),$(filter $(AH_UNITY_EXCLUDE),$(1)))
AH_UI_OBJECTS := $(call ah_objects,$(call ah_loose,$(AH_SRCS))) \
    $(AH_UNITY_UI:.cpp=.o)
AH_GRAPHICS_OBJECTS := $(call ah_objects,$(call ah_loose,$(AH_GRAPHICS_SRCS))) \
    $(AH_UNITY_GRAPHICS:.cpp=.o)
AH_ECS_OBJECTS := $(call ah_objects,$(call ah_loose,$(AH_ECS_SRCS))) \
    $(AH_UNITY_ECS:.cpp=.o)
AH_PLAIN_OBJECTS := $(call ah_objects,$(AH_NO_PCH_SRCS))
AH_OBJECTS := $(AH_UI_OBJECTS) $(AH_GRAPHICS_OBJECTS) $(AH_ECS_OBJECTS) \
    $(AH_PLAIN_OBJECTS) $(AH_IMPL_OBJECTS)

# One PCH per profile actually used. Computing a path runs the compiler's
# --version, so an unused profile costs nothing and a used one costs that.
AH_PCH_DIR := $(AH_BUILD_DIR)/pch
AH_PCH_ARGS = --out $(AH_PCH_DIR) --backend $(AH_BACKEND) \
    --cxx "$(CXX)" --language $(AH_LANGUAGE) \
    $(foreach h,$(AH_PCH_BEFORE),--include-before $(h)) \
    $(foreach h,$(AH_PCH_AFTER),--include-after $(h))
ah_pch_path = $(shell $(PYTHON3) $(AH_TOOLS)/ah_pch.py path --profile $(1) \
    $(AH_PCH_ARGS) -- $(AH_COMPILE_FLAGS))

AH_PCH_UI :=
AH_PCH_GRAPHICS :=
AH_PCH_ECS :=
ifeq ($(AH_PCH),1)
ifneq ($(strip $(AH_UI_OBJECTS)),)
AH_PCH_UI := $(call ah_pch_path,ui)
endif
ifneq ($(strip $(AH_GRAPHICS_OBJECTS)),)
AH_PCH_GRAPHICS := $(call ah_pch_path,graphics)
endif
ifneq ($(strip $(AH_ECS_OBJECTS)),)
AH_PCH_ECS := $(call ah_pch_path,ecs)
endif
endif
AH_PCHS := $(AH_PCH_UI) $(AH_PCH_GRAPHICS) $(AH_PCH_ECS)
ifeq ($(AH_PCH),1)
ifneq ($(strip $(AH_UI_OBJECTS) $(AH_GRAPHICS_OBJECTS) $(AH_ECS_OBJECTS)),)
ifeq ($(strip $(AH_PCHS)),)
$(error tools/ah_pch.py produced no PCH path; run it by hand to see why)
endif
endif
endif

# Target-specific, so one pattern rule compiles every source and the profile
# rides on the object list it came from.
AH_PCH_FOR =
$(AH_UI_OBJECTS): AH_PCH_FOR = $(AH_PCH_UI)
$(AH_GRAPHICS_OBJECTS): AH_PCH_FOR = $(AH_PCH_GRAPHICS)
$(AH_ECS_OBJECTS): AH_PCH_FOR = $(AH_PCH_ECS)
$(AH_UI_OBJECTS): $(AH_PCH_UI)
$(AH_GRAPHICS_OBJECTS): $(AH_PCH_GRAPHICS)
$(AH_ECS_OBJECTS): $(AH_PCH_ECS)

$(AH_PCH_UI): AH_PCH_PROFILE = ui
$(AH_PCH_GRAPHICS): AH_PCH_PROFILE = graphics
$(AH_PCH_ECS): AH_PCH_PROFILE = ecs
$(AH_PCHS):
	@mkdir -p $(dir $@)
	$(PYTHON3) $(AH_TOOLS)/ah_pch.py build --profile $(AH_PCH_PROFILE) \
	    $(AH_PCH_ARGS) -- $(AH_COMPILE_FLAGS) > /dev/null

# The check is a Python start per compile and worth it: the alternative is a
# file that compiles the wrong backend and says nothing.
define AH_COMPILE
	@mkdir -p $(dir $@)
	$(if $(AH_PCH_FOR),$(PYTHON3) $(AH_TOOLS)/ah_pch.py check $< -- $(AH_COMPILE_FLAGS))
	$(AH_CXX) $(AH_COMPILE_FLAGS) $(AH_LANGUAGE_FLAG) $(AH_DEPFLAGS) \
	    $(if $(AH_PCH_FOR),-include-pch $(AH_PCH_FOR)) -c $< -o $@
endef

$(AH_BUILD_DIR)/obj/%.o: %.cpp
	$(AH_COMPILE)

$(AH_BUILD_DIR)/obj/%.o: %.cc
	$(AH_COMPILE)

# The generated file includes its members by absolute path, so the depfile
# lists them all and ah_pch.py check follows them before a PCH is allowed.
$(AH_UNITY_DIR)/%.o: $(AH_UNITY_DIR)/%.cpp
	$(AH_COMPILE)

# Implementation objects, compiled once in this configuration and never with
# a PCH: files.cpp and settings.cpp define the sentinels that say they were
# compiled, and sokol_impl.cc defines SOKOL_IMPL, so each is exactly the file
# ah_pch.py check refuses. The canonical sokol TU is the web example's; there
# is no second copy to keep in step.
$(AH_BUILD_DIR)/impl/files.o: $(AH_ROOT)/src/plugins/files.cpp
	@mkdir -p $(dir $@)
	$(AH_CXX) $(AH_COMPILE_FLAGS) $(AH_LANGUAGE_FLAG) $(AH_DEPFLAGS) -c $< -o $@

$(AH_BUILD_DIR)/impl/settings.o: $(AH_ROOT)/src/plugins/settings.cpp
	@mkdir -p $(dir $@)
	$(AH_CXX) $(AH_COMPILE_FLAGS) $(AH_LANGUAGE_FLAG) $(AH_DEPFLAGS) -c $< -o $@

$(AH_BUILD_DIR)/impl/file_watcher.o: $(AH_ROOT)/src/plugins/file_watcher.cpp
	@mkdir -p $(dir $@)
	$(AH_CXX) $(AH_COMPILE_FLAGS) $(AH_LANGUAGE_FLAG) $(AH_DEPFLAGS) -c $< -o $@

$(AH_BUILD_DIR)/impl/yyjson.o: $(AH_ROOT)/vendor/yyjson/yyjson.c
	@mkdir -p $(dir $@)
	$(AH_CC) -std=c99 -Wall -Wextra $(AH_OPT) $(AH_C_DEBUG_FLAGS) \
	    $(AH_DEPFLAGS) -c $< -o $@

$(AH_BUILD_DIR)/impl/sokol.o: $(AH_ROOT)/examples/web/sokol_impl.cc
	@mkdir -p $(dir $@)
	$(AH_CXX) $(AH_COMPILE_FLAGS) $(AH_LANGUAGE_FLAG) $(AH_DEPFLAGS) -c $< -o $@

.PHONY: ah-clean ah-print
ah-clean:
	rm -rf $(AH_BUILD_DIR)

ah-print:
	@echo "backend=$(AH_BACKEND) language=$(AH_LANGUAGE) debug=$(AH_DEBUG) cache=$(AH_CACHE) pch=$(AH_PCH) unity=$(AH_UNITY)"
	@echo "objects: $(AH_OBJECTS)"
	@echo "pchs: $(AH_PCHS)"
	@echo "unity: $(AH_UNITY_UI) $(AH_UNITY_GRAPHICS) $(AH_UNITY_ECS)"
	@echo "flags: $(AH_COMPILE_FLAGS)"

-include $(addsuffix .d,$(AH_OBJECTS) $(AH_PCHS))

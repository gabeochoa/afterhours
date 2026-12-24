# Game compile glue: PCH, objects, deps, debug, cache, impl. See docs/build-speed.md.

AH_ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))..)
AH_TOOLS := $(AH_ROOT)/tools

AH_BACKEND ?= raylib
AH_BUILD_DIR ?= build/afterhours
AH_DEBUG ?= full
AH_CACHE ?= none
AH_PCH ?= 1
AH_OPT ?= -O0
PYTHON3 ?= python3

# Make's default CXX is c++; ?= would not replace it.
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

# full: types per object. modules: types in PCH. line: backtraces. none: CI.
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

# ccache refuses PCH TUs without this sloppiness; hash_dir stays (debug paths).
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

# Pin <afterhours/...> to this checkout, not a sibling clone.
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

# -MD, not -MMD: -isystem headers are omitted by -MMD.
AH_DEPFLAGS = -MD -MP -MF $@.d

AH_IMPL ?= files $(if $(filter sokol,$(AH_BACKEND)),sokol)
AH_IMPL_OBJECTS := $(addprefix $(AH_BUILD_DIR)/impl/,$(addsuffix .o,$(AH_IMPL)))

ah_objects = $(addprefix $(AH_BUILD_DIR)/obj/,$(addsuffix .o,$(basename $(1))))
AH_UI_OBJECTS := $(call ah_objects,$(AH_SRCS))
AH_GRAPHICS_OBJECTS := $(call ah_objects,$(AH_GRAPHICS_SRCS))
AH_ECS_OBJECTS := $(call ah_objects,$(AH_ECS_SRCS))
AH_PLAIN_OBJECTS := $(call ah_objects,$(AH_NO_PCH_SRCS))
AH_OBJECTS := $(AH_UI_OBJECTS) $(AH_GRAPHICS_OBJECTS) $(AH_ECS_OBJECTS) \
    $(AH_PLAIN_OBJECTS) $(AH_IMPL_OBJECTS)

# Computing a PCH path runs --version; skip unused profiles.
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

# Target-specific: one pattern rule, profile rides on the object list.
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

# Check per compile: the alternative is silently compiling the wrong backend.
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

# Never PCH these: they define compiled sentinels or SOKOL_IMPL.
$(AH_BUILD_DIR)/impl/files.o: $(AH_ROOT)/src/plugins/files.cpp
$(AH_BUILD_DIR)/impl/settings.o: $(AH_ROOT)/src/plugins/settings.cpp
$(AH_BUILD_DIR)/impl/file_watcher.o: $(AH_ROOT)/src/plugins/file_watcher.cpp
$(AH_BUILD_DIR)/impl/sokol.o: $(AH_ROOT)/examples/web/sokol_impl.cc
$(addprefix $(AH_BUILD_DIR)/impl/,files.o settings.o file_watcher.o sokol.o):
	@mkdir -p $(dir $@)
	$(AH_CXX) $(AH_COMPILE_FLAGS) $(AH_LANGUAGE_FLAG) $(AH_DEPFLAGS) -c $< -o $@

$(AH_BUILD_DIR)/impl/yyjson.o: $(AH_ROOT)/vendor/yyjson/yyjson.c
	@mkdir -p $(dir $@)
	$(AH_CC) -std=c99 -Wall -Wextra $(AH_OPT) $(AH_C_DEBUG_FLAGS) \
	    $(AH_DEPFLAGS) -c $< -o $@

.PHONY: ah-clean ah-print
ah-clean:
	rm -rf $(AH_BUILD_DIR)

ah-print:
	@echo "backend=$(AH_BACKEND) language=$(AH_LANGUAGE) debug=$(AH_DEBUG) cache=$(AH_CACHE) pch=$(AH_PCH)"
	@echo "objects: $(AH_OBJECTS)"
	@echo "pchs: $(AH_PCHS)"
	@echo "flags: $(AH_COMPILE_FLAGS)"

-include $(addsuffix .d,$(AH_OBJECTS) $(AH_PCHS))

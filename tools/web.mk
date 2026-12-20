# afterhours/tools/web.mk — opt-in Emscripten/WebAssembly packaging for raylib games.
#
# Nothing in afterhours calls this; include it from your game Makefile when you
# want `make web`. Example:
#
#   WEB_NAME := MyGame
#   WEB_VERSION := 0.1.0
#   WEB_SRCS := $(SRC_FILES) vendor/afterhours/src/plugins/files.cpp
#   WEB_CXXFLAGS := -std=c++23 -O2 -DNDEBUG -DPLATFORM_WEB \
#       -DAFTER_HOURS_USE_RAYLIB $(INCLUDES) ...
#   OBJ_DIR := ./output
#   RAYLIB_WEB_SRC := /path/to/raylib   # source tree with PLATFORM_WEB .a
#   include vendor/afterhours/tools/web.mk
#
# Optional before include:
#   define WEB_STAGE_TRIM
#   	rm -rf $(1)/dev_only_assets
#   endef
#
# Known-good link flags (do not "improve" without re-testing audio):
#   - no ALLOW_MEMORY_GROWTH (miniaudio ScriptProcessorNode + HEAPF32 views)
#   - EXPORTED_RUNTIME_METHODS includes HEAPF32
#   - ASYNCIFY for a blocking main loop
#   - tools/web/shell.html (fullscreen gesture + full-bleed canvas)
#
# Objects with depfiles, a per-configuration PCH and an optional cache, the
# same arrangement as the native glue. This file used to have objects and
# none of the rest: no .d, so a header edit rebuilt nothing and the browser
# ran the old game, and a phony link, so every make paid Asyncify again
# whether anything had changed or not.
#
#   WEB_PROFILE   release | dev                 (release)
#   WEB_LOOP      blocking | callback           (blocking)
#   WEB_ASYNCIFY  auto | 0 | 1                  (auto)
#   WEB_PCH       0 compiles everything plain   (1)
#   WEB_CACHE     none | ccache                 (none)
#
# dev is -O1 with line tables in its own output directory, so switching
# profiles never reads the other one's objects. Its flags come after
# WEB_CXXFLAGS, because the last -O wins and a game that copied the old -O2
# list years ago should still get a dev build. Release adds nothing: the
# flags a game already states are its release flags.
#
# Asyncify dominates the link and a blocking loop cannot run without it, so
# "only in release where possible" is a property of the loop, not the
# profile. A callback game (emscripten_set_main_loop, sokol) gets no
# Asyncify in either profile. A blocking raylib loop keeps it in both, at
# -O1 in dev, because a dev build that hangs the tab is not faster.
# WEB_ASYNCIFY=0 says the game knows better.

# Directory of this file (…/afterhours/tools/), even when included from a game.
AH_WEB_MK_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
AH_WEB_SHELL_SRC := $(AH_WEB_MK_DIR)web/shell.html

.PHONY: web web-build web-serve web-clean web-raylib web-stage-resources

WEB_NAME ?= Game
WEB_VERSION ?= 0.1.0
WEB_TITLE ?= $(WEB_NAME)
WEB_RESOURCES_DIR ?= resources
OBJ_DIR ?= ./output
WEB_PROFILE ?= release
WEB_LOOP ?= blocking
WEB_ASYNCIFY ?= auto
WEB_PCH ?= 1
WEB_CACHE ?= none
WEB_EMXX ?= em++
WEB_EMCC ?= emcc
PYTHON3 ?= python3

ifneq ($(filter-out dev release,$(WEB_PROFILE)),)
$(error WEB_PROFILE is "$(WEB_PROFILE)"; use dev or release)
endif
ifneq ($(filter-out blocking callback,$(WEB_LOOP)),)
$(error WEB_LOOP is "$(WEB_LOOP)"; use blocking or callback)
endif
ifneq ($(filter-out auto 0 1,$(WEB_ASYNCIFY)),)
$(error WEB_ASYNCIFY is "$(WEB_ASYNCIFY)"; use auto, 0 or 1)
endif
ifneq ($(filter-out none ccache,$(WEB_CACHE)),)
$(error WEB_CACHE is "$(WEB_CACHE)"; use none or ccache)
endif

# ---- Emscripten toolchain ---------------------------------------------------
EMSDK ?= F:/emsdk
EMSCRIPTEN ?= $(EMSDK)/upstream/emscripten
EMSDK_NODE_DIR := $(lastword $(sort $(wildcard $(EMSDK)/node/*)))
# MSYS make recipes use /bin/sh, which does NOT search F:/... on PATH — only
# /f/... style. cygpath converts when present; otherwise leave as-is (Unix).
EMSDK_PATH := $(shell cygpath -u '$(EMSDK)' 2>/dev/null)
ifeq ($(strip $(EMSDK_PATH)),)
EMSDK_PATH := $(EMSDK)
endif
EMSCRIPTEN_PATH := $(EMSDK_PATH)/upstream/emscripten
EMSDK_NODE_PATH := $(shell cygpath -u '$(EMSDK_NODE_DIR)' 2>/dev/null)
ifeq ($(strip $(EMSDK_NODE_PATH)),)
EMSDK_NODE_PATH := $(EMSDK_NODE_DIR)
endif

ifeq ($(shell command -v em++ >/dev/null 2>&1 && echo ok),)
  ifneq ($(wildcard $(EMSCRIPTEN)/em++)$(wildcard $(EMSCRIPTEN)/em++.bat),)
    export PATH := $(EMSCRIPTEN_PATH):$(EMSDK_PATH):$(EMSDK_NODE_PATH):$(PATH)
    export EMSDK
    export EMSDK_NODE := $(EMSDK_NODE_DIR)/node.exe
  endif
endif

RAYLIB_WEB_SRC ?= F:/raylib-src
RAYLIB_WEB_A ?= $(RAYLIB_WEB_SRC)/src/libraylib.a
WEB_INITIAL_MEMORY ?= 536870912

# Release keeps the path it always had, zip included.
WEB_OUT := $(OBJ_DIR)/web$(if $(filter dev,$(WEB_PROFILE)),-dev)
# Objects and PCHs beside the output, not in it: web zips the output
# directory, and a 100 MB PCH is not a game.
WEB_BUILD_DIR := $(WEB_OUT)-build
WEB_OBJ := $(WEB_BUILD_DIR)/obj
WEB_RES := $(WEB_OUT)/resources
WEB_HTML := $(WEB_OUT)/index.html
WEB_SHELL := $(WEB_OUT)/shell.html
WEB_ZIP_NAME := $(WEB_NAME)-$(WEB_VERSION)-web.zip
WEB_ZIP := $(OBJ_DIR)/$(WEB_ZIP_NAME)

ifeq ($(strip $(WEB_SRCS)),)
$(error WEB_SRCS is empty: set it to your game source list before including afterhours/tools/web.mk)
endif
ifneq ($(strip $(filter-out %.cpp %.cc %.c,$(WEB_SRCS))),)
$(error WEB_SRCS has sources this cannot compile: $(filter-out %.cpp %.cc %.c,$(WEB_SRCS)))
endif
# The extension stays in the object name, so src/x.cpp and src/x.c are two
# objects. Sources are relative to the game makefile and objects mirror
# them; paths with spaces are not supported, here or anywhere else in these
# makefiles.
WEB_OBJS := $(addprefix $(WEB_OBJ)/,$(addsuffix .o,$(WEB_SRCS)))

WEB_INCLUDES ?= -isystem vendor/ -Isrc/ -I$(RAYLIB_WEB_SRC)/src
WEB_DEFS ?= -DPLATFORM_WEB -DAFTER_HOURS_USE_RAYLIB -DFMT_HEADER_ONLY \
	-DVector2Type=raylib::Vector2 -DRectangleType=raylib::Rectangle \
	-DTextureType=raylib::Texture2D
WEB_CXXFLAGS ?= -std=c++23 -O2 -DNDEBUG -Wall -Wno-unused-command-line-argument \
	$(WEB_DEFS) $(WEB_INCLUDES)

WEB_CFLAGS ?= -O2 -Wall -Wno-unused-command-line-argument \
	$(WEB_DEFS) $(WEB_INCLUDES)

ifeq ($(WEB_PROFILE),dev)
WEB_PROFILE_FLAGS ?= -O1 -UNDEBUG -gline-tables-only
else
WEB_PROFILE_FLAGS ?=
endif

# ccache wraps the clang inside em++, not em++ itself, which is what
# EM_COMPILER_WRAPPER is for. The sloppiness is the PCH contract from
# tools/afterhours.mk: without pch_defines,time_macros ccache will not cache
# a translation unit that includes a PCH at all.
ifeq ($(WEB_CACHE),ccache)
export EM_COMPILER_WRAPPER := ccache
CCACHE_SLOPPINESS ?= pch_defines,time_macros,include_file_mtime,include_file_ctime
CCACHE_BASEDIR ?= $(HOME)
CCACHE_MAXSIZE ?= 50G
export CCACHE_SLOPPINESS CCACHE_BASEDIR CCACHE_MAXSIZE
endif

ifeq ($(WEB_ASYNCIFY),auto)
WEB_USE_ASYNCIFY := $(if $(filter blocking,$(WEB_LOOP)),1,0)
else
WEB_USE_ASYNCIFY := $(WEB_ASYNCIFY)
endif
WEB_ASYNCIFY_FLAGS := $(if $(filter 1,$(WEB_USE_ASYNCIFY)),\
	-sASYNCIFY -sASYNCIFY_STACK_SIZE=1048576)

# ah_compile.py reads each compile and decides whether a PCH is honest for
# it, so files.cpp, an STB implementation and replaced logging stay plain
# without the game listing its sources twice. --allow-optimised because the
# web is -O2 everywhere, and that is a game rather than a benchmark
# singleton. -MD, not -MMD: afterhours arrives through -isystem, and -MMD
# omits system headers by definition.
WEB_COMPILE_PREFIX :=
ifneq ($(WEB_PCH),0)
WEB_COMPILE_PREFIX := $(PYTHON3) $(AH_WEB_MK_DIR)ah_compile.py \
	--pch-dir $(WEB_BUILD_DIR)/pch --allow-optimised --
endif
WEB_DEPFLAGS = -MD -MP -MF $@.d

WEB_LDFLAGS := $(RAYLIB_WEB_A) \
	-sUSE_GLFW=3 $(WEB_ASYNCIFY_FLAGS) \
	-sFORCE_FILESYSTEM=1 \
	-sINITIAL_MEMORY=$(WEB_INITIAL_MEMORY) \
	-sEXPORTED_RUNTIME_METHODS=ccall,cwrap,HEAPF32,HEAPU8 \
	-sMINIFY_HTML=0 \
	--shell-file $(WEB_SHELL) \
	--preload-file $(WEB_RES)@$(WEB_RESOURCES_DIR) \
	-o $(WEB_HTML)

define WEB_CHECK_EMCC
	@command -v $(WEB_EMXX) >/dev/null 2>&1 || { \
	  echo "em++ not found. Install/activate the Emscripten SDK:"; \
	  echo "  EMSDK=$(EMSDK)"; \
	  echo "  PowerShell (note the leading dot):  . $(EMSDK)/emsdk_env.ps1"; \
	  echo "  cmd.exe:   $(EMSDK)/emsdk_env.bat"; \
	  echo "  Unix:      source \"\$$HOME/emsdk/emsdk_env.sh\""; \
	  exit 1; \
	}
endef

# Optional trim hook: games may `define WEB_STAGE_TRIM` … `endef` with $(1)=staged dir.
ifndef WEB_STAGE_TRIM
define WEB_STAGE_TRIM
endef
endif

$(RAYLIB_WEB_A):
	@$(MAKE) web-raylib

web-raylib:
	$(WEB_CHECK_EMCC)
	@test -f $(RAYLIB_WEB_SRC)/src/Makefile || { \
	  echo "raylib web sources not found at $(RAYLIB_WEB_SRC)"; \
	  echo "Clone them, e.g.: git clone --depth 1 --branch 5.5 https://github.com/raysan5/raylib.git $(RAYLIB_WEB_SRC)"; \
	  exit 1; \
	}
	$(MAKE) -C $(RAYLIB_WEB_SRC)/src PLATFORM=PLATFORM_WEB RAYLIB_LIBTYPE=STATIC
	@test -f $(RAYLIB_WEB_A) || { echo "expected $(RAYLIB_WEB_A)"; exit 1; }

# File targets, so a make where nothing changed does nothing. Staging used
# to rm -rf and copy on every build, and the link was phony, which together
# meant Asyncify ran again for no edit at all. Directories are prerequisites
# as well as files, because deleting a resource changes no remaining file.
WEB_RESOURCE_FILES := $(shell find $(WEB_RESOURCES_DIR) \( -type f -o -type d \) 2>/dev/null)
WEB_RES_STAMP := $(WEB_OUT)/.resources.stamp

$(WEB_SHELL): $(AH_WEB_SHELL_SRC)
	@mkdir -p $(dir $@)
	@sed 's/WEB_TITLE_PLACEHOLDER/$(WEB_TITLE)/g' $(AH_WEB_SHELL_SRC) > $@

$(WEB_RES_STAMP): $(WEB_RESOURCE_FILES)
	@test -d $(WEB_RESOURCES_DIR) || { echo "WEB_RESOURCES_DIR $(WEB_RESOURCES_DIR) does not exist"; exit 1; }
	@rm -rf $(WEB_RES)
	@mkdir -p $(WEB_RES) $(WEB_OUT)
	@cp -R $(WEB_RESOURCES_DIR)/. $(WEB_RES)/
	@$(call WEB_STAGE_TRIM,$(WEB_RES))
	@touch $@

web-stage-resources: $(WEB_SHELL) $(WEB_RES_STAMP)

define WEB_CXX_OBJECT
	$(WEB_CHECK_EMCC)
	@mkdir -p $(dir $@)
	$(WEB_COMPILE_PREFIX) $(WEB_EMXX) $(WEB_CXXFLAGS) $(WEB_PROFILE_FLAGS) $(WEB_DEPFLAGS) -c $< -o $@
endef

$(WEB_OBJ)/%.cpp.o: %.cpp | $(RAYLIB_WEB_A)
	$(WEB_CXX_OBJECT)

$(WEB_OBJ)/%.cc.o: %.cc | $(RAYLIB_WEB_A)
	$(WEB_CXX_OBJECT)

# yyjson and friends: C, no PCH, dependencies like everything else.
$(WEB_OBJ)/%.c.o: %.c | $(RAYLIB_WEB_A)
	$(WEB_CHECK_EMCC)
	@mkdir -p $(dir $@)
	$(WEB_EMCC) $(WEB_CFLAGS) $(WEB_PROFILE_FLAGS) $(WEB_DEPFLAGS) -c $< -o $@

$(WEB_HTML): $(WEB_OBJS) $(RAYLIB_WEB_A) $(WEB_SHELL) $(WEB_RES_STAMP)
	$(WEB_CHECK_EMCC)
	@mkdir -p $(WEB_OUT)
	$(WEB_EMXX) $(WEB_CXXFLAGS) $(WEB_PROFILE_FLAGS) $(WEB_OBJS) $(WEB_LDFLAGS)
	@echo "Web build: $(WEB_HTML) ($(WEB_PROFILE), $(WEB_LOOP) loop, asyncify $(WEB_USE_ASYNCIFY))"

web-build: $(WEB_HTML)

web: web-build
	@rm -f $(WEB_ZIP)
	@# Both in subshells: the old spelling cd-ed once, failed to find
	@# Windows tar on Unix, then looked for the output inside itself.
	@(cd $(OBJ_DIR) && /c/Windows/System32/tar.exe -a -cf $(WEB_ZIP_NAME) $(notdir $(WEB_OUT))) 2>/dev/null \
	  || (cd $(OBJ_DIR) && zip -r -q $(WEB_ZIP_NAME) $(notdir $(WEB_OUT)))
	@echo "Packaged: $(WEB_ZIP) ($$(du -h $(WEB_ZIP) | cut -f1))"

web-serve: web-build
	@echo "Serving http://localhost:8000/index.html  (ctrl-c to stop)"
	@cd $(WEB_OUT) && python3 -m http.server 8000

web-clean:
	rm -rf $(OBJ_DIR)/web $(OBJ_DIR)/web-dev $(OBJ_DIR)/web-build $(OBJ_DIR)/web-dev-build $(WEB_ZIP)

.PHONY: web-print
web-print:
	@echo "profile=$(WEB_PROFILE) loop=$(WEB_LOOP) asyncify=$(WEB_USE_ASYNCIFY) pch=$(WEB_PCH) cache=$(WEB_CACHE)"
	@echo "out: $(WEB_OUT)"
	@echo "objects: $(WEB_OBJS)"
	@echo "flags: $(WEB_CXXFLAGS) $(WEB_PROFILE_FLAGS)"

-include $(addsuffix .d,$(WEB_OBJS))

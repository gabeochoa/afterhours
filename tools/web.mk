# afterhours/tools/web.mk — opt-in Emscripten/WebAssembly packaging.
#
# Nothing in afterhours calls this; include it from your game Makefile when you
# want `make web`. Sokol needs nothing but the Emscripten SDK:
#
#   WEB_BACKEND := sokol
#   WEB_NAME := MyGame
#   WEB_SRCS := $(SRC_FILES) vendor/afterhours/src/plugins/files.cpp
#   WEB_RESOURCES_DIR := resources        # empty for a game with none
#   include vendor/afterhours/tools/web.mk
#
# Raylib is the default backend, so existing Makefiles keep working, and it
# still needs a raylib source tree:
#
#   WEB_NAME := MyGame
#   WEB_VERSION := 0.1.0
#   WEB_SRCS := $(SRC_FILES) vendor/afterhours/src/plugins/files.cpp
#   OBJ_DIR := ./output
#   RAYLIB_WEB_SRC := /path/to/raylib   # source tree with PLATFORM_WEB .a
#   include vendor/afterhours/tools/web.mk
#
# WEB_SRCS may list .cpp, .cc and .c files, which matters because settings
# needs vendor/yyjson/yyjson.c compiled as C. The sokol implementation TU is
# added for you unless WEB_SRCS already names one. `make web-test` boots the
# build in headless Chrome through tools/web_smoke_test.py; WEB_TEST_ARGS
# passes it things only the game knows, like the save it should find:
#
#   WEB_TEST_ARGS := --query testsave=1 --expect-storage my_save_v2
#
# Optional before include:
#   define WEB_STAGE_TRIM
#   	rm -rf $(1)/dev_only_assets
#   endef
#
# Known-good raylib link flags (do not "improve" without re-testing audio):
#   - no ALLOW_MEMORY_GROWTH (miniaudio ScriptProcessorNode + HEAPF32 views)
#   - EXPORTED_RUNTIME_METHODS includes HEAPF32
#   - ASYNCIFY for a blocking main loop
# Sokol gets the opposite memory setting, because sokol_app drives
# requestAnimationFrame and no miniaudio heap view has to survive growth. Its
# flags come from examples/web and plant-the-wasteland, which shipped them.

# Directory of this file (…/afterhours/tools/), even when included from a game.
AH_WEB_MK_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
AH_WEB_ROOT := $(abspath $(AH_WEB_MK_DIR)..)
AH_WEB_SHELL_SRC := $(AH_WEB_MK_DIR)web/shell.html

.PHONY: web web-build web-serve web-clean web-raylib web-stage-resources web-test

WEB_BACKEND ?= raylib
ifeq ($(filter $(WEB_BACKEND),raylib sokol),)
$(error WEB_BACKEND '$(WEB_BACKEND)' is not one of: raylib sokol)
endif
WEB_NAME ?= Game
WEB_VERSION ?= 0.1.0
WEB_TITLE ?= $(WEB_NAME)
WEB_RESOURCES_DIR ?= resources
OBJ_DIR ?= ./output

# Pin <afterhours/...> to this checkout whatever its directory is called; a
# bare -isystem on the parent silently picks up a sibling clone.
AH_WEB_INCLUDE_ROOT := $(abspath $(OBJ_DIR))/.afh-include
$(shell mkdir -p '$(AH_WEB_INCLUDE_ROOT)' && ln -sfn '$(AH_WEB_ROOT)' '$(AH_WEB_INCLUDE_ROOT)/afterhours')

# ---- Emscripten toolchain ---------------------------------------------------
ifeq ($(origin EMSDK),undefined)
EMSDK := $(if $(wildcard $(HOME)/emsdk/upstream/emscripten/em++),$(HOME)/emsdk,F:/emsdk)
endif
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
    export PATH := $(EMSCRIPTEN_PATH):$(EMSDK_PATH)/upstream/bin:$(EMSDK_NODE_PATH)/bin:$(EMSDK_PATH):$(PATH)
    export EMSDK
    # Full paths, not just PATH: the make 3.81 macOS ships looks for a recipe
    # program in the PATH it started with, so exporting a new one isn't enough.
    EMXX ?= $(EMSCRIPTEN_PATH)/em++
    EMCC ?= $(EMSCRIPTEN_PATH)/emcc
  endif
endif

EMXX ?= em++
EMCC ?= emcc
RAYLIB_WEB_SRC ?= F:/raylib-src
RAYLIB_WEB_A ?= $(RAYLIB_WEB_SRC)/src/libraylib.a
ifeq ($(WEB_BACKEND),sokol)
WEB_INITIAL_MEMORY ?= 67108864
AH_WEB_BACKEND_DEPS :=
else
WEB_INITIAL_MEMORY ?= 536870912
AH_WEB_BACKEND_DEPS := $(RAYLIB_WEB_A)
endif

WEB_OUT := $(OBJ_DIR)/web
WEB_OBJ := $(WEB_OUT)/obj
WEB_RES := $(WEB_OUT)/resources
WEB_HTML := $(WEB_OUT)/index.html
WEB_SHELL := $(WEB_OUT)/shell.html
WEB_ZIP_NAME := $(WEB_NAME)-$(WEB_VERSION)-web.zip
WEB_ZIP := $(OBJ_DIR)/$(WEB_ZIP_NAME)

ifeq ($(strip $(WEB_SRCS)),)
$(error WEB_SRCS is empty — set it to your game source list before including afterhours/tools/web.mk)
endif
ifneq ($(filter-out %.cpp %.cc %.c,$(WEB_SRCS)),)
$(error WEB_SRCS may only list .cpp, .cc and .c files, not: $(filter-out %.cpp %.cc %.c,$(WEB_SRCS)))
endif
WEB_OBJS := $(patsubst %.cpp,$(WEB_OBJ)/%.o,$(filter %.cpp,$(WEB_SRCS))) \
	$(patsubst %.cc,$(WEB_OBJ)/%.o,$(filter %.cc,$(WEB_SRCS))) \
	$(patsubst %.c,$(WEB_OBJ)/%.o,$(filter %.c,$(WEB_SRCS)))
ifeq ($(WEB_BACKEND),sokol)
ifeq ($(filter %sokol_impl.cc %sokol_impl.cpp,$(WEB_SRCS)),)
# The one sokol implementation TU, shared rather than copied per game.
WEB_SOKOL_IMPL ?= $(AH_WEB_ROOT)/examples/web/sokol_impl.cc
WEB_OBJS += $(WEB_OBJ)/afterhours/sokol_impl.o
endif
endif

AH_WEB_INCLUDES := -isystem $(AH_WEB_INCLUDE_ROOT) -isystem $(AH_WEB_ROOT)/vendor \
	-isystem vendor/ -Isrc/
ifeq ($(WEB_BACKEND),sokol)
WEB_INCLUDES ?= $(AH_WEB_INCLUDES)
WEB_DEFS ?= -DAFTER_HOURS_USE_SOKOL -DFMT_HEADER_ONLY
else
WEB_INCLUDES ?= $(AH_WEB_INCLUDES) -I$(RAYLIB_WEB_SRC)/src
WEB_DEFS ?= -DPLATFORM_WEB -DAFTER_HOURS_USE_RAYLIB -DFMT_HEADER_ONLY \
	-DVector2Type=raylib::Vector2 -DRectangleType=raylib::Rectangle \
	-DTextureType=raylib::Texture2D
endif
WEB_CXXFLAGS ?= -std=c++23 -O2 -DNDEBUG -Wall -Wno-unused-command-line-argument \
	$(WEB_DEFS) $(WEB_INCLUDES)

AH_WEB_PRELOAD := $(if $(strip $(WEB_RESOURCES_DIR)),--preload-file $(WEB_RES)@$(WEB_RESOURCES_DIR))
ifeq ($(WEB_BACKEND),sokol)
WEB_LDFLAGS := -sUSE_WEBGL2=1 -sFULL_ES3=1 -sALLOW_MEMORY_GROWTH=1 \
	-sINITIAL_MEMORY=$(WEB_INITIAL_MEMORY) \
	-sEXPORTED_FUNCTIONS=_main,_malloc,_free \
	-sMINIFY_HTML=0 \
	--shell-file $(WEB_SHELL) $(AH_WEB_PRELOAD) $(WEB_EXTRA_LDFLAGS) \
	-o $(WEB_HTML)
else
WEB_LDFLAGS := $(RAYLIB_WEB_A) \
	-sUSE_GLFW=3 -sASYNCIFY -sASYNCIFY_STACK_SIZE=1048576 \
	-sFORCE_FILESYSTEM=1 \
	-sINITIAL_MEMORY=$(WEB_INITIAL_MEMORY) \
	-sEXPORTED_RUNTIME_METHODS=ccall,cwrap,HEAPF32,HEAPU8 \
	-sMINIFY_HTML=0 \
	--shell-file $(WEB_SHELL) $(AH_WEB_PRELOAD) $(WEB_EXTRA_LDFLAGS) \
	-o $(WEB_HTML)
endif

define WEB_CHECK_EMCC
	@command -v $(EMXX) >/dev/null 2>&1 || { \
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

# Only on the raylib backend: the default F:/ path has a colon in it, which
# make reads as a broken target pattern and refuses the whole file.
ifeq ($(WEB_BACKEND),raylib)
$(RAYLIB_WEB_A):
	@$(MAKE) web-raylib
endif

web-raylib:
	$(WEB_CHECK_EMCC)
	@test -f $(RAYLIB_WEB_SRC)/src/Makefile || { \
	  echo "raylib web sources not found at $(RAYLIB_WEB_SRC)"; \
	  echo "Clone them, e.g.: git clone --depth 1 --branch 5.5 https://github.com/raysan5/raylib.git $(RAYLIB_WEB_SRC)"; \
	  exit 1; \
	}
	$(MAKE) -C $(RAYLIB_WEB_SRC)/src PLATFORM=PLATFORM_WEB RAYLIB_LIBTYPE=STATIC
	@test -f $(RAYLIB_WEB_A) || { echo "expected $(RAYLIB_WEB_A)"; exit 1; }

web-stage-resources:
	@rm -rf $(WEB_RES)
ifneq ($(strip $(WEB_RESOURCES_DIR)),)
	@test -d $(WEB_RESOURCES_DIR) || { echo "WEB_RESOURCES_DIR '$(WEB_RESOURCES_DIR)' does not exist (set it empty for a game with no resources)"; exit 1; }
	@mkdir -p $(WEB_RES)
	@cp -R $(WEB_RESOURCES_DIR)/. $(WEB_RES)/
	@$(call WEB_STAGE_TRIM,$(WEB_RES))
endif
	@mkdir -p $(WEB_OUT)
	@sed 's/WEB_TITLE_PLACEHOLDER/$(WEB_TITLE)/g' $(AH_WEB_SHELL_SRC) > $(WEB_SHELL)

AH_WEB_DEPFLAGS = -MD -MP -MF $(@:.o=.d) -MT $@

$(WEB_OBJ)/%.o: %.cpp | $(AH_WEB_BACKEND_DEPS)
	$(WEB_CHECK_EMCC)
	@mkdir -p $(dir $@)
	$(EMXX) $(WEB_CXXFLAGS) $(AH_WEB_DEPFLAGS) -c $< -o $@

$(WEB_OBJ)/%.o: %.cc | $(AH_WEB_BACKEND_DEPS)
	$(WEB_CHECK_EMCC)
	@mkdir -p $(dir $@)
	$(EMXX) $(WEB_CXXFLAGS) $(AH_WEB_DEPFLAGS) -c $< -o $@

$(WEB_OBJ)/%.o: %.c | $(AH_WEB_BACKEND_DEPS)
	$(WEB_CHECK_EMCC)
	@mkdir -p $(dir $@)
	$(EMCC) -std=c99 -O2 -Wall $(AH_WEB_DEPFLAGS) -c $< -o $@

ifneq ($(WEB_SOKOL_IMPL),)
$(WEB_OBJ)/afterhours/sokol_impl.o: $(WEB_SOKOL_IMPL)
	$(WEB_CHECK_EMCC)
	@mkdir -p $(dir $@)
	$(EMXX) $(WEB_CXXFLAGS) $(AH_WEB_DEPFLAGS) -c $< -o $@
endif

web-build: $(AH_WEB_BACKEND_DEPS) web-stage-resources $(WEB_OBJS)
	$(WEB_CHECK_EMCC)
	@mkdir -p $(WEB_OUT)
	$(EMXX) $(WEB_CXXFLAGS) $(WEB_OBJS) $(WEB_LDFLAGS)
	@echo "Web build: $(WEB_HTML)"

web: web-build
	@rm -f $(WEB_ZIP)
	@cd $(OBJ_DIR) && { /c/Windows/System32/tar.exe -a --exclude=web/obj -cf $(WEB_ZIP_NAME) web 2>/dev/null \
	  || zip -r -q $(WEB_ZIP_NAME) web -x 'web/obj/*'; }
	@echo "Packaged: $(WEB_ZIP) ($$(du -h $(WEB_ZIP) | cut -f1))"

web-test: web-build
	python3 $(AH_WEB_MK_DIR)web_smoke_test.py --dir $(WEB_OUT) $(WEB_TEST_ARGS)

web-serve: web-build
	@echo "Serving http://localhost:8000/index.html  (ctrl-c to stop)"
	@cd $(WEB_OUT) && python3 -m http.server 8000

web-clean:
	rm -rf $(WEB_OUT) $(WEB_ZIP)

-include $(WEB_OBJS:.o=.d)

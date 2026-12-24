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
#   include vendor/afterhours/tools/web.mk
#
# That is enough on macOS, Linux, and Windows: emsdk defaults to ~/emsdk
# (em++ already on PATH wins, so a Homebrew emscripten just works), and
# raylib is cloned into $(OBJ_DIR)/raylib-src on the first web build. Set
# any of these before the include to say otherwise:
#
#   EMSDK := F:/emsdk                   # an emsdk that isn't in your home dir
#   RAYLIB_WEB_SRC := /path/to/raylib   # a checkout you already have
#   RAYLIB_WEB_VERSION := 5.5           # tag the automatic clone checks out
#   WEB_AUTO_CLONE_RAYLIB := 0          # never touch the network; print how
#   WEB_INITIAL_MEMORY := 268435456     # 256 MB, if 128 MB isn't enough
#   WEB_USE_ASYNCIFY := 0               # your loop is emscripten_set_main_loop
#
# Optional before include:
#   define WEB_STAGE_TRIM
#   	rm -rf $(1)/dev_only_assets
#   endef
#
# Known-good link flags (do not "improve" without re-testing audio):
#   - no ALLOW_MEMORY_GROWTH (miniaudio ScriptProcessorNode + HEAPF32 views)
#   - EXPORTED_RUNTIME_METHODS includes HEAPF32
#   - ASYNCIFY for a blocking main loop (WEB_USE_ASYNCIFY := 0 for a
#     callback loop; the stack size below goes with it)
#   - tools/web/shell.html (fullscreen gesture + full-bleed canvas)

# Directory of this file (…/afterhours/tools/), even when included from a game.
AH_WEB_MK_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
AH_WEB_SHELL_SRC := $(AH_WEB_MK_DIR)web/shell.html

.PHONY: web web-build web-serve web-clean web-raylib web-stage-resources

WEB_NAME ?= Game
WEB_VERSION ?= 0.1.0
WEB_TITLE ?= $(WEB_NAME)
WEB_RESOURCES_DIR ?= resources
OBJ_DIR ?= ./output

# ---- Emscripten toolchain ---------------------------------------------------
# ~/emsdk is where emsdk's own instructions put it on every platform.
# emsdk_env exports EMSDK, and ?= leaves that alone, so an activated
# toolchain always beats this guess.
EMSDK ?= $(HOME)/emsdk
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
    # emsdk ships node.exe on Windows and bin/node everywhere else. This
    # used to say node.exe unconditionally, which pointed a Unix build
    # that found its emsdk here at a file that doesn't exist.
    ifneq ($(wildcard $(EMSDK_NODE_DIR)/node.exe),)
      export EMSDK_NODE := $(EMSDK_NODE_DIR)/node.exe
    else ifneq ($(wildcard $(EMSDK_NODE_DIR)/bin/node),)
      export EMSDK_NODE := $(EMSDK_NODE_DIR)/bin/node
    endif
  endif
endif

# Raylib lives under the build directory by default, next to the objects it
# produces, so a fresh clone of a game builds for the web without anyone
# first deciding where raylib goes on this particular machine. The
# $(RAYLIB_WEB_SRC)/src/Makefile rule below does the clone.
RAYLIB_WEB_SRC ?= $(OBJ_DIR)/raylib-src
RAYLIB_WEB_VERSION ?= 5.5
WEB_AUTO_CLONE_RAYLIB ?= 1
RAYLIB_WEB_A ?= $(RAYLIB_WEB_SRC)/src/libraylib.a

# 128 MB. The old 512 MB asks mobile Safari for half a gigabyte before the
# game has drawn anything, and Safari often answers by killing the tab.
# Growth isn't the escape hatch it looks like: ALLOW_MEMORY_GROWTH
# reallocates the buffer under miniaudio's cached HEAPF32 views and the
# audio dies, which is why the header of this file says not to enable it.
# So the number has to cover the game's real peak, and that peak is heap
# and decoded assets rather than the preloaded files, which Emscripten
# keeps on the JavaScript side. 128 MB is mailboy's upper suggestion and
# twice what the sokol arm settled on in #586, because raylib carries the
# larger runtime. A game that genuinely needs more sets
# WEB_INITIAL_MEMORY and gets exactly what it asked for.
WEB_INITIAL_MEMORY ?= 134217728

# Asyncify rewrites the whole module so a blocking while loop can yield to
# the browser. A game on emscripten_set_main_loop already yields, and pays
# the size and speed cost for nothing. This stays on by default: turning it
# off under a blocking loop doesn't produce a smaller game, it produces a
# hung tab.
WEB_USE_ASYNCIFY ?= 1
ifeq ($(WEB_USE_ASYNCIFY),1)
WEB_ASYNCIFY_FLAGS := -sASYNCIFY -sASYNCIFY_STACK_SIZE=1048576
else ifeq ($(WEB_USE_ASYNCIFY),0)
WEB_ASYNCIFY_FLAGS :=
else
$(error WEB_USE_ASYNCIFY must be 0 or 1, not '$(WEB_USE_ASYNCIFY)')
endif
ifeq ($(filter 0 1,$(WEB_AUTO_CLONE_RAYLIB)),)
$(error WEB_AUTO_CLONE_RAYLIB must be 0 or 1, not '$(WEB_AUTO_CLONE_RAYLIB)')
endif

WEB_OUT := $(OBJ_DIR)/web
WEB_OBJ := $(WEB_OUT)/obj
WEB_RES := $(WEB_OUT)/resources
WEB_HTML := $(WEB_OUT)/index.html
WEB_SHELL := $(WEB_OUT)/shell.html
WEB_ZIP_NAME := $(WEB_NAME)-$(WEB_VERSION)-web.zip
WEB_ZIP := $(OBJ_DIR)/$(WEB_ZIP_NAME)

ifeq ($(strip $(WEB_SRCS)),)
$(error WEB_SRCS is empty — set it to your game .cpp list before including afterhours/tools/web.mk)
endif
WEB_OBJS := $(WEB_SRCS:%.cpp=$(WEB_OBJ)/%.o)

WEB_INCLUDES ?= -isystem vendor/ -Isrc/ -I$(RAYLIB_WEB_SRC)/src
WEB_DEFS ?= -DPLATFORM_WEB -DAFTER_HOURS_USE_RAYLIB -DFMT_HEADER_ONLY \
	-DVector2Type=raylib::Vector2 -DRectangleType=raylib::Rectangle \
	-DTextureType=raylib::Texture2D
WEB_CXXFLAGS ?= -std=c++23 -O2 -DNDEBUG -Wall -Wno-unused-command-line-argument \
	$(WEB_DEFS) $(WEB_INCLUDES)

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
	@command -v em++ >/dev/null 2>&1 || { \
	  echo "em++ not found. Install/activate the Emscripten SDK:"; \
	  echo "  EMSDK=$(EMSDK)"; \
	  echo "  PowerShell (note the leading dot):  . $(EMSDK)/emsdk_env.ps1"; \
	  echo "  cmd.exe:   $(EMSDK)/emsdk_env.bat"; \
	  echo "  Unix:      source \"$(EMSDK)/emsdk_env.sh\""; \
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

# A file target rather than a check inside web-raylib: make already knows
# whether the checkout is there, `make -n` can show the clone without
# running it, and a game that points RAYLIB_WEB_SRC at a real checkout
# never sees this rule fire.
ifeq ($(WEB_AUTO_CLONE_RAYLIB),1)
$(RAYLIB_WEB_SRC)/src/Makefile:
	@echo "Cloning raylib $(RAYLIB_WEB_VERSION) into $(RAYLIB_WEB_SRC) (WEB_AUTO_CLONE_RAYLIB := 0 to stop this)"
	@mkdir -p $(dir $(RAYLIB_WEB_SRC))
	git clone --depth 1 --branch $(RAYLIB_WEB_VERSION) https://github.com/raysan5/raylib.git $(RAYLIB_WEB_SRC)
else
$(RAYLIB_WEB_SRC)/src/Makefile:
	@echo "raylib web sources not found at $(RAYLIB_WEB_SRC), and WEB_AUTO_CLONE_RAYLIB is 0"; \
	 echo "Clone them yourself, or point RAYLIB_WEB_SRC at a checkout you have:"; \
	 echo "  git clone --depth 1 --branch $(RAYLIB_WEB_VERSION) https://github.com/raysan5/raylib.git $(RAYLIB_WEB_SRC)"; \
	 exit 1
endif

web-raylib: $(RAYLIB_WEB_SRC)/src/Makefile
	$(WEB_CHECK_EMCC)
	$(MAKE) -C $(RAYLIB_WEB_SRC)/src PLATFORM=PLATFORM_WEB RAYLIB_LIBTYPE=STATIC
	@test -f $(RAYLIB_WEB_A) || { echo "expected $(RAYLIB_WEB_A)"; exit 1; }

web-stage-resources:
	@rm -rf $(WEB_RES)
	@mkdir -p $(WEB_RES)
	@cp -R $(WEB_RESOURCES_DIR)/. $(WEB_RES)/
	@$(call WEB_STAGE_TRIM,$(WEB_RES))
	@mkdir -p $(WEB_OUT)
	@sed 's/WEB_TITLE_PLACEHOLDER/$(WEB_TITLE)/g' $(AH_WEB_SHELL_SRC) > $(WEB_SHELL)

$(WEB_OBJ)/%.o: %.cpp | $(RAYLIB_WEB_A)
	$(WEB_CHECK_EMCC)
	@mkdir -p $(dir $@)
	em++ $(WEB_CXXFLAGS) -c $< -o $@

web-build: $(RAYLIB_WEB_A) web-stage-resources $(WEB_OBJS)
	$(WEB_CHECK_EMCC)
	@mkdir -p $(WEB_OUT)
	em++ $(WEB_CXXFLAGS) $(WEB_OBJS) $(WEB_LDFLAGS)
	@echo "Web build: $(WEB_HTML)"

web: web-build
	@rm -f $(WEB_ZIP)
	@cd $(OBJ_DIR) && /c/Windows/System32/tar.exe -a -cf $(WEB_ZIP_NAME) web 2>/dev/null \
	  || (cd $(OBJ_DIR) && zip -r -q $(WEB_ZIP_NAME) web)
	@echo "Packaged: $(WEB_ZIP) ($$(du -h $(WEB_ZIP) | cut -f1))"

web-serve: web-build
	@echo "Serving http://localhost:8000/index.html  (ctrl-c to stop)"
	@cd $(WEB_OUT) && python3 -m http.server 8000

web-clean:
	rm -rf $(WEB_OUT) $(WEB_ZIP)

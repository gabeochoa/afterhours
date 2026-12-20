# afterhours/tools/game.mk — the shared desktop build for a game.
#
# A game's whole Makefile is its own facts, then this include:
#
#   APP_NAME := my_game
#   BACKEND := sokol
#   SOURCES := $(wildcard src/*.cpp)
#   include vendor/afterhours/tools/game.mk
#
# Inputs (all optional except APP_NAME):
#   APP_NAME          required; names the binary and AFTERHOURS_APP_NAME
#   BACKEND           sokol (default) | raylib | none
#   SOURCES           C++ sources, relative paths (default: src/*.cpp)
#   APP_VERSION       default 0.1.0; AFTERHOURS_APP_VERSION + package names
#   APP_ID            bundle id, only `make package` on macOS needs it
#   PLUGINS           library TUs (default: files settings; settings pulls
#                     in files and yyjson as C). Also: file_watcher, or empty
#   RESOURCES_DIR     default resources when it exists; empty disables it
#   OUTPUT_DIR        default output (Windows gets output/win)
#   OPT               default -O0        COVERAGE=1  native, own object tree
#   EXTRA_CXXFLAGS / EXTRA_INCLUDES / EXTRA_LDFLAGS / EXTRA_OBJECT_DEPS
#                     the seams a game (or a PCH, or ccache wrapper) uses;
#                     this file does not build a PCH or a compiled core
#   ENTITLEMENTS      passed to codesign by `make sign` / `make package`
#   RAYLIB_WINDOWS_DIR  vendored Windows raylib (headers + libraylibdll.a);
#                     required for a raylib Windows build, no path is guessed
#
# Targets: all (default), run, clean, sign, windows, package, package-windows.
# `make windows` cross-compiles from macOS with `zig c++ -target
# x86_64-windows-gnu`; sokol becomes Vulkan there, which is the only backend
# that needs no vendored library. Web is tools/web.mk.

ifeq ($(strip $(APP_NAME)),)
$(error APP_NAME is required — set it before including afterhours/tools/game.mk (it names the binary, so a copied Makefile cannot keep another game's name))
endif
ifneq ($(shell printf '%s' '$(APP_NAME)' | tr -d 'A-Za-z0-9_-'),)
$(error APP_NAME '$(APP_NAME)' may only contain letters, digits, '-' and '_')
endif

BACKEND ?= sokol
ifeq ($(filter $(BACKEND),sokol raylib none),)
$(error BACKEND '$(BACKEND)' is not one of: sokol raylib none)
endif
TARGET ?=
ifneq ($(filter-out windows,$(TARGET)),)
$(error TARGET '$(TARGET)' is not supported — leave it empty for a native build, or use TARGET=windows)
endif
APP_VERSION ?= 0.1.0
OUTPUT_DIR ?= output
OPT ?= -O0
PLUGINS ?= files settings

ifeq ($(origin RESOURCES_DIR),undefined)
RESOURCES_DIR := $(if $(wildcard resources),resources)
else ifneq ($(strip $(RESOURCES_DIR)),)
ifeq ($(wildcard $(RESOURCES_DIR)),)
$(error RESOURCES_DIR '$(RESOURCES_DIR)' does not exist)
endif
endif

SOURCES ?= $(sort $(wildcard src/*.cpp))
ifeq ($(strip $(SOURCES)),)
$(error SOURCES is empty — list the game's .cpp files before including afterhours/tools/game.mk)
endif
ifneq ($(filter-out %.cpp,$(SOURCES)),)
$(error SOURCES may only list .cpp files, not: $(filter-out %.cpp,$(SOURCES)))
endif
ifneq ($(filter /% ../% %/../%,$(SOURCES)),)
$(error SOURCES must be paths inside the game, not: $(filter /% ../% %/../%,$(SOURCES)))
endif

ifeq ($(COVERAGE),1)
ifeq ($(TARGET),windows)
$(error COVERAGE=1 is native only)
endif
endif

AH_GAME_TOOLS := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
AH_GAME_ROOT := $(abspath $(AH_GAME_TOOLS)..)
AH_GAME_UNAME := $(shell uname -s)

# Private symlink root, so <afterhours/...> is this checkout even when the
# clone or submodule directory has another name (examples/catalog/common.mk).
AH_GAME_INCLUDE_ROOT := $(abspath $(OUTPUT_DIR))/.afh-include
$(shell mkdir -p '$(AH_GAME_INCLUDE_ROOT)' && ln -sfn '$(AH_GAME_ROOT)' '$(AH_GAME_INCLUDE_ROOT)/afterhours')

ifeq ($(origin CXX),default)
CXX := clang++
endif
ifeq ($(origin CC),default)
CC := clang
endif

ifeq ($(TARGET),windows)
AH_GAME_OUT := $(OUTPUT_DIR)/win
AH_GAME_EXE := $(AH_GAME_OUT)/$(APP_NAME).exe
AH_GAME_CXX := zig c++ -target x86_64-windows-gnu
AH_GAME_CC := zig cc -target x86_64-windows-gnu
else
AH_GAME_OUT := $(OUTPUT_DIR)
AH_GAME_EXE := $(AH_GAME_OUT)/$(APP_NAME)
AH_GAME_CXX := $(CXX)
AH_GAME_CC := $(CC)
endif
ifeq ($(COVERAGE),1)
AH_GAME_OBJ := $(AH_GAME_OUT)/objs-coverage
else
AH_GAME_OBJ := $(AH_GAME_OUT)/objs
endif

BUILD_ID ?= $(shell h=$$(git rev-parse --short HEAD 2>/dev/null); if [ -n "$$h" ]; then git diff --quiet 2>/dev/null || h=$$h-dirty; echo $$h; else echo dev; fi)
# Objects depend on this file, so a new commit cannot leave the old build id
# stamped into a binary that never recompiled. It is rewritten only on change.
AH_GAME_STAMP := $(AH_GAME_OBJ)/.build-stamp
$(shell mkdir -p '$(AH_GAME_OBJ)'; s='$(APP_NAME) $(APP_VERSION) $(BUILD_ID) $(BACKEND) $(TARGET) $(OPT) $(COVERAGE)'; [ "$$(cat '$(AH_GAME_STAMP)' 2>/dev/null)" = "$$s" ] || printf '%s' "$$s" > '$(AH_GAME_STAMP)')

AH_GAME_WARNINGS := -Wall -Wextra -Wpedantic -Wuninitialized -Wshadow \
	-Wconversion -Werror \
	-Wno-deprecated-volatile -Wno-missing-field-initializers \
	-Wno-c99-extensions -Wno-unused-function -Wno-sign-conversion \
	-Wno-implicit-int-float-conversion
AH_GAME_CXXFLAGS = -std=c++23 $(OPT) -g $(AH_GAME_WARNINGS) \
	-DAFTERHOURS_APP_NAME='"$(APP_NAME)"' \
	-DAFTERHOURS_APP_VERSION='"$(APP_VERSION)"' \
	-DAFTERHOURS_BUILD_ID='"$(BUILD_ID)"' \
	$(AH_GAME_BACKEND_DEFINE) $(AH_GAME_COVERAGE_FLAGS) $(EXTRA_CXXFLAGS)
AH_GAME_INCLUDES = -isystem $(AH_GAME_INCLUDE_ROOT) \
	-isystem $(AH_GAME_ROOT)/vendor \
	$(if $(wildcard vendor),-isystem vendor) \
	$(AH_GAME_PLATFORM_INCLUDES) -Isrc $(EXTRA_INCLUDES)
AH_GAME_COVERAGE_FLAGS :=
AH_GAME_COVERAGE_LDFLAGS :=
AH_GAME_PLATFORM_INCLUDES :=
AH_GAME_LDFLAGS :=

ifneq ($(TARGET),windows)
BREW_PREFIX ?= $(shell brew --prefix 2>/dev/null)
ifeq ($(strip $(BREW_PREFIX)),)
BREW_PREFIX := /opt/homebrew
endif
# fmt lives here. Native only: Homebrew headers have no business in a
# Windows cross-compile, where the game vendors what it uses under vendor/.
ifneq ($(wildcard $(BREW_PREFIX)/include),)
AH_GAME_PLATFORM_INCLUDES += -isystem $(BREW_PREFIX)/include
endif
endif

# ---- Backend ---------------------------------------------------------------
ifeq ($(BACKEND),none)
AH_GAME_BACKEND_DEFINE := -DAFTER_HOURS_USE_NONE
else ifeq ($(BACKEND),sokol)
ifeq ($(TARGET),windows)
AH_GAME_BACKEND_DEFINE := -DAFTER_HOURS_USE_VULKAN
AH_GAME_PLATFORM_INCLUDES += -isystem $(AH_GAME_ROOT)/vendor/vulkan/include
AH_GAME_LDFLAGS += -lvulkan-1 -lkernel32 -luser32 -lgdi32
AH_GAME_VULKAN_LIB := $(AH_GAME_OBJ)/libvulkan-1.a
else ifeq ($(AH_GAME_UNAME),Darwin)
AH_GAME_BACKEND_DEFINE := -DAFTER_HOURS_USE_SOKOL
AH_GAME_LDFLAGS += -framework Metal -framework MetalKit -framework Cocoa \
	-framework QuartzCore -framework AudioToolbox -framework Foundation
else
$(error game.mk: the sokol backend needs an explicit graphics API on $(AH_GAME_UNAME), so it only builds sokol on macOS, Windows and web)
endif
else ifeq ($(TARGET),windows)
ifeq ($(strip $(RAYLIB_WINDOWS_DIR)),)
$(error RAYLIB_WINDOWS_DIR is required for a raylib Windows build — afterhours does not vendor a Windows raylib, and guessing a path is how stray F:/ includes spread between games)
endif
AH_GAME_RAYLIB_WIN_LIB := $(firstword $(wildcard $(RAYLIB_WINDOWS_DIR)/libraylibdll.a $(RAYLIB_WINDOWS_DIR)/libraylib.a))
ifeq ($(AH_GAME_RAYLIB_WIN_LIB),)
$(error no libraylibdll.a or libraylib.a in RAYLIB_WINDOWS_DIR '$(RAYLIB_WINDOWS_DIR)')
endif
AH_GAME_BACKEND_DEFINE := -DAFTER_HOURS_USE_RAYLIB
AH_GAME_PLATFORM_INCLUDES += -I$(RAYLIB_WINDOWS_DIR)
AH_GAME_LDFLAGS += $(AH_GAME_RAYLIB_WIN_LIB) -lopengl32 -lgdi32 -lwinmm
WINDOWS_EXTRA_FILES += $(wildcard $(RAYLIB_WINDOWS_DIR)/raylib.dll)
else
AH_GAME_BACKEND_DEFINE := -DAFTER_HOURS_USE_RAYLIB
ifneq ($(strip $(RAYLIB_PREFIX)),)
AH_GAME_PLATFORM_INCLUDES += -I$(RAYLIB_PREFIX)/include
AH_GAME_LDFLAGS += $(if $(wildcard $(RAYLIB_PREFIX)/lib/libraylib.a),$(RAYLIB_PREFIX)/lib/libraylib.a,-L$(RAYLIB_PREFIX)/lib -lraylib)
else ifeq ($(shell pkg-config --exists raylib 2>/dev/null && echo yes),yes)
AH_GAME_PLATFORM_INCLUDES += $(shell pkg-config --cflags raylib)
AH_GAME_LDFLAGS += $(shell pkg-config --libs raylib)
else
AH_GAME_RAYLIB_PREFIX := $(shell brew --prefix raylib 2>/dev/null)
ifeq ($(strip $(AH_GAME_RAYLIB_PREFIX)),)
AH_GAME_RAYLIB_PREFIX := /opt/homebrew/Cellar/raylib/5.5
endif
AH_GAME_PLATFORM_INCLUDES += -I$(AH_GAME_RAYLIB_PREFIX)/include
AH_GAME_LDFLAGS += $(AH_GAME_RAYLIB_PREFIX)/lib/libraylib.a
endif
# pkg-config does not reliably carry these, and a static raylib needs them.
ifeq ($(AH_GAME_UNAME),Darwin)
AH_GAME_LDFLAGS += -framework OpenGL -framework CoreFoundation -framework Cocoa \
	-framework IOKit -framework CoreGraphics -framework CoreVideo \
	-framework QuartzCore -framework CoreAudio -lobjc
else ifeq ($(AH_GAME_UNAME),Linux)
AH_GAME_LDFLAGS += -lGL -lX11 -lEGL
endif
endif

ifeq ($(COVERAGE),1)
# zig ships no LLVM profile runtime, so coverage uses the system compiler.
AH_GAME_CXX := clang++
AH_GAME_CC := clang
ifeq ($(AH_GAME_UNAME),Darwin)
AH_GAME_COVERAGE_FLAGS := -fprofile-instr-generate -fcoverage-mapping
AH_GAME_COVERAGE_LDFLAGS := -fprofile-instr-generate
else
AH_GAME_COVERAGE_FLAGS := --coverage
AH_GAME_COVERAGE_LDFLAGS := --coverage
endif
endif

ifeq ($(TARGET),windows)
# files.cpp (sago) and sokol_audio both call COM; the old examples never
# linked files.cpp, which is why nobody had hit the missing ole32.
AH_GAME_LDFLAGS += -lole32 -lshell32
endif

# ---- Objects ---------------------------------------------------------------
ifneq ($(filter settings,$(PLUGINS)),)
PLUGINS += files
endif
PLUGINS := $(sort $(PLUGINS))
ifneq ($(filter-out files settings file_watcher,$(PLUGINS)),)
$(error PLUGINS has no library TU named: $(filter-out files settings file_watcher,$(PLUGINS)) (known: files settings file_watcher))
endif

AH_GAME_OBJECTS := $(SOURCES:%.cpp=$(AH_GAME_OBJ)/game/%.o)
AH_GAME_OBJECTS += $(PLUGINS:%=$(AH_GAME_OBJ)/afterhours/%.o)
ifneq ($(filter settings,$(PLUGINS)),)
AH_GAME_OBJECTS += $(AH_GAME_OBJ)/afterhours/yyjson.o
endif
ifeq ($(BACKEND),sokol)
# The one sokol implementation TU, shared with the web example and the tests
# rather than copied again. Its Objective-C++ window half stays with the
# entry floatinghotel already filed.
SOKOL_IMPL ?= $(AH_GAME_ROOT)/examples/web/sokol_impl.cc
AH_GAME_OBJECTS += $(AH_GAME_OBJ)/afterhours/sokol_impl.o
endif
ifeq ($(BACKEND)-$(TARGET),raylib-windows)
AH_GAME_OBJECTS += $(AH_GAME_OBJ)/afterhours/headless_gl_windows.o
endif

AH_GAME_DEPFLAGS = -MD -MP -MF $(@:.o=.d) -MT $@
AH_GAME_COMPILE = $(AH_GAME_CXX) $(AH_GAME_CXXFLAGS) $(AH_GAME_INCLUDES) \
	$(AH_GAME_DEPFLAGS) -c $< -o $@

.DEFAULT_GOAL := all
.PHONY: all run clean sign windows package package-windows game-resources

all: $(AH_GAME_EXE) game-resources

$(AH_GAME_OBJ)/game/%.o: %.cpp $(AH_GAME_STAMP) $(EXTRA_OBJECT_DEPS)
	@mkdir -p $(dir $@)
	$(AH_GAME_COMPILE)

# Library TUs are not the game's code to keep warning-clean.
$(AH_GAME_OBJ)/afterhours/%.o: AH_GAME_WARNINGS += -Wno-error

# files.cpp forces the none backend on Windows, so passing the game's
# backend define too would trip config.h's mutual-exclusion error.
$(AH_GAME_OBJ)/afterhours/files.o: $(AH_GAME_ROOT)/src/plugins/files.cpp $(AH_GAME_STAMP)
	@mkdir -p $(dir $@)
	$(AH_GAME_CXX) $(filter-out $(AH_GAME_BACKEND_DEFINE),$(AH_GAME_CXXFLAGS)) $(if $(filter windows,$(TARGET)),-DAFTER_HOURS_USE_NONE,$(AH_GAME_BACKEND_DEFINE)) $(AH_GAME_INCLUDES) $(AH_GAME_DEPFLAGS) -c $< -o $@

$(AH_GAME_OBJ)/afterhours/settings.o: $(AH_GAME_ROOT)/src/plugins/settings.cpp $(AH_GAME_STAMP)
	@mkdir -p $(dir $@)
	$(AH_GAME_COMPILE)

$(AH_GAME_OBJ)/afterhours/file_watcher.o: $(AH_GAME_ROOT)/src/plugins/file_watcher.cpp $(AH_GAME_STAMP)
	@mkdir -p $(dir $@)
	$(AH_GAME_COMPILE)

$(AH_GAME_OBJ)/afterhours/headless_gl_windows.o: $(AH_GAME_ROOT)/src/graphics/platform/headless_gl_windows.cpp $(AH_GAME_STAMP)
	@mkdir -p $(dir $@)
	$(AH_GAME_COMPILE)

$(AH_GAME_OBJ)/afterhours/yyjson.o: $(AH_GAME_ROOT)/vendor/yyjson/yyjson.c $(AH_GAME_STAMP)
	@mkdir -p $(dir $@)
	$(AH_GAME_CC) -std=c99 $(OPT) -g -Wall -Wextra $(AH_GAME_DEPFLAGS) -c $< -o $@

ifeq ($(BACKEND),sokol)
$(AH_GAME_OBJ)/afterhours/sokol_impl.o: $(SOKOL_IMPL) $(AH_GAME_STAMP)
	@mkdir -p $(dir $@)
	$(AH_GAME_CXX) $(AH_GAME_CXXFLAGS) $(AH_GAME_INCLUDES) $(if $(filter windows,$(TARGET)),,-x objective-c++) $(AH_GAME_DEPFLAGS) -c $< -o $@
endif

ifneq ($(AH_GAME_VULKAN_LIB),)
$(AH_GAME_VULKAN_LIB): $(AH_GAME_ROOT)/vendor/vulkan/vulkan-1.def
	@mkdir -p $(dir $@)
	zig dlltool -d $< -l $@ -m i386:x86-64
endif

$(AH_GAME_EXE): $(AH_GAME_OBJECTS) $(AH_GAME_VULKAN_LIB)
	@mkdir -p $(dir $@)
	$(AH_GAME_CXX) $(OPT) -g $(AH_GAME_OBJECTS) $(if $(AH_GAME_VULKAN_LIB),-L$(AH_GAME_OBJ)) $(AH_GAME_LDFLAGS) $(AH_GAME_COVERAGE_LDFLAGS) $(EXTRA_LDFLAGS) -o $@
	@echo "Built $@ ($(APP_NAME) $(APP_VERSION), $(BUILD_ID), $(BACKEND)$(if $(TARGET),/$(TARGET)))"

game-resources:
ifneq ($(strip $(RESOURCES_DIR)),)
	@mkdir -p $(AH_GAME_OUT)/resources
	@rsync -a --delete $(RESOURCES_DIR)/ $(AH_GAME_OUT)/resources/
endif

run: all
	$(AH_GAME_EXE)

clean:
	rm -rf $(AH_GAME_OBJ) $(AH_GAME_EXE) $(AH_GAME_EXE).dSYM

sign: $(AH_GAME_EXE)
ifeq ($(TARGET)-$(AH_GAME_UNAME),-Darwin)
	codesign -s $(if $(SIGN_IDENTITY),$(SIGN_IDENTITY),-) -f $(if $(ENTITLEMENTS),--entitlements $(ENTITLEMENTS)) $(AH_GAME_EXE)
else
	@echo "sign is macOS only" >&2; exit 1
endif

ifeq ($(TARGET),windows)
windows: all
package-windows: package
else
windows:
	$(MAKE) TARGET=windows all
package-windows:
	$(MAKE) TARGET=windows package
endif

ifeq ($(TARGET),windows)
AH_GAME_PACKAGE_DIR := $(AH_GAME_OUT)/$(APP_NAME)-$(APP_VERSION)-windows
package: $(AH_GAME_EXE)
	@bash $(AH_GAME_TOOLS)mk_bundle.sh --platform windows --exe $(AH_GAME_EXE) \
	    --name $(APP_NAME) --version $(APP_VERSION) --out $(AH_GAME_PACKAGE_DIR) \
	    $(if $(RESOURCES_DIR),--resources $(RESOURCES_DIR)) \
	    $(foreach f,$(WINDOWS_EXTRA_FILES),--extra-file $(f))
	@rm -f $(AH_GAME_PACKAGE_DIR).zip
	@cd $(AH_GAME_OUT) && zip -r -q $(notdir $(AH_GAME_PACKAGE_DIR)).zip $(notdir $(AH_GAME_PACKAGE_DIR))
	@echo "Packaged $(AH_GAME_PACKAGE_DIR).zip"
else ifeq ($(AH_GAME_UNAME),Darwin)
package: $(AH_GAME_EXE)
	@test -n "$(APP_ID)" || { echo "APP_ID is required for make package (e.g. APP_ID := com.example.$(APP_NAME))" >&2; exit 1; }
	@bash $(AH_GAME_TOOLS)mk_bundle.sh --exe $(AH_GAME_EXE) --name $(APP_NAME) \
	    --id $(APP_ID) --version $(APP_VERSION) --out $(AH_GAME_OUT)/$(APP_NAME).app \
	    $(if $(RESOURCES_DIR),--resources $(RESOURCES_DIR)) \
	    $(if $(ENTITLEMENTS),--entitlements $(ENTITLEMENTS) --sign $(if $(SIGN_IDENTITY),$(SIGN_IDENTITY),-))
	@echo "Packaged $(AH_GAME_OUT)/$(APP_NAME).app"
else
package:
	@echo "game.mk packages macOS and Windows; $(AH_GAME_UNAME) packaging is not implemented" >&2; exit 1
endif

-include $(AH_GAME_OBJECTS:.o=.d)

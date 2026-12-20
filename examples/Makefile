# Makefile for afterhours examples/benchmarks
#
# Usage:
#   make              - Build all examples and benchmarks
#   make run          - Build and run graphics example
#   make test         - Build and run tests from ../tests
#   make clean        - Remove build artifacts

CXX := clang++
include ../tools/debug.mk
CXXFLAGS := -std=c++20 -Wall -Wextra $(AH_DEBUG_FLAGS)
CXXFLAGS_RAYLIB := $(CXXFLAGS) -DAFTER_HOURS_USE_RAYLIB=

# Optimized flags for profiling (keeps debug symbols for sampling)
CXXFLAGS_OPT := -std=c++20 -Wall -Wextra -O2 $(AH_DEBUG_FLAGS) -fno-omit-frame-pointer
CXXFLAGS_OPT_RAYLIB := $(CXXFLAGS_OPT) -DAFTER_HOURS_USE_RAYLIB=

# Paths
# Homebrew prefix differs per machine (/opt/homebrew on Apple-Silicon default,
# ~/homebrew for a per-user install). Auto-detect via `brew --prefix raylib`
# and fall back to the classic Cellar path. Override on the CLI if needed:
#   make RAYLIB_PREFIX=/path/to/raylib
RAYLIB_PREFIX := $(shell brew --prefix raylib 2>/dev/null)
ifeq ($(RAYLIB_PREFIX),)
    RAYLIB_PREFIX := /opt/homebrew/Cellar/raylib/5.5
endif
RAYLIB_INCLUDE := $(RAYLIB_PREFIX)/include
RAYLIB_LIB := $(RAYLIB_PREFIX)/lib
# fmt is header-only here; its headers live under the Homebrew include dir.
BREW_PREFIX := $(shell brew --prefix 2>/dev/null)
ifeq ($(BREW_PREFIX),)
    BREW_PREFIX := /opt/homebrew
endif

# Pin <afterhours/...> to THIS checkout regardless of the directory's name.
# A bare `-isystem ../..` resolves <afterhours/...> to the *parent* of the
# checkout dir, which only works when the checkout is literally named
# `afterhours`. In a git worktree (or any differently-named clone) that silently
# picks up a *sibling* `afterhours` checkout. Generate a private include dir
# containing a symlink named exactly `afterhours` -> this checkout root, and use
# it as the sole afterhours root.
AFTERHOURS_ROOT := $(realpath ..)
# One for the whole repo, so tests and examples with the same flags share a PCH.
INCLUDE_ROOT := $(AFTERHOURS_ROOT)/output/.afh-include
$(shell mkdir -p $(INCLUDE_ROOT) && ln -sfn $(AFTERHOURS_ROOT) $(INCLUDE_ROOT)/afterhours)

# -MD, not -MMD: afterhours headers arrive via -isystem, and -MMD omits system
# headers by definition, which would leave them untracked. See tests/Makefile.
DEPFLAGS := -MD -MP

INCLUDES := -isystem $(INCLUDE_ROOT) -isystem $(AFTERHOURS_ROOT)/vendor -isystem $(BREW_PREFIX)/include
INCLUDES_RAYLIB := -I$(RAYLIB_INCLUDE) $(INCLUDES)

# Platform-specific settings
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
    LDFLAGS_RAYLIB := $(RAYLIB_LIB)/libraylib.a -framework OpenGL -framework CoreFoundation -framework Cocoa -framework IOKit -framework CoreGraphics -framework CoreVideo -framework QuartzCore -framework CoreAudio -lobjc
else ifeq ($(UNAME_S),Linux)
    LDFLAGS_RAYLIB := -L$(RAYLIB_LIB) -lraylib -lGL -lX11 -lEGL
endif

# Header-only library - no additional source files needed

# All build products land in the repo-wide output/ dir (see
# examples/catalog/common.mk) instead of littering the source tree.
OUT := $(AFTERHOURS_ROOT)/output
$(shell mkdir -p $(OUT))

# Objects and per-configuration PCHs, as in tests/Makefile. The flags stay
# stated per binary below and propagate to its object; tools/ah_compile.py
# decides from the compile it was handed whether a PCH is honest, so the
# optimised profiling builds stay plain and the UI examples do not.
PYTHON3 ?= python3
AH_COMPILE := $(PYTHON3) $(AFTERHOURS_ROOT)/tools/ah_compile.py --pch-dir $(OUT)/pch
OBJ := $(OUT)/obj/examples-$(AH_DEBUG)
# AH_FULL_DEBUG_EXAMPLES="graphics_example" for standalone debug info.
AH_COMPILE_ARGS =
AH_DEBUG_OVERRIDE =
AH_FULL_DEBUG_EXAMPLES ?=
$(addprefix $(OUT)/,$(AH_FULL_DEBUG_EXAMPLES)): AH_COMPILE_ARGS = --no-pch
$(addprefix $(OUT)/,$(AH_FULL_DEBUG_EXAMPLES)): AH_DEBUG_OVERRIDE = -g
CXXFLAGS_T = $(CXXFLAGS)
INCLUDES_T = $(INCLUDES)
LDFLAGS_T =
define AH_EXAMPLE_COMPILE
	@mkdir -p $(dir $@)
	$(AH_COMPILE) $(AH_COMPILE_ARGS) -- $(CXX) $(CXXFLAGS_T) $(AH_DEBUG_OVERRIDE) $(DEPFLAGS) -MF $@.d $(INCLUDES_T) -c $< -o $@
endef
.PRECIOUS: $(OBJ)/%.o
$(OBJ)/%.o: %.cpp
	$(AH_EXAMPLE_COMPILE)

EXAMPLE_BINS_PATHS := $(addprefix $(OUT)/,graphics_example drawing_3d_example headless_validation imm_visual_check on_draw_example text_input_placeholder perf_stress_test calendar_stress_test perf_stress_test_opt calendar_stress_test_opt profile_harness)
EXAMPLE_BINS := graphics_example drawing_3d_example headless_validation imm_visual_check on_draw_example text_input_placeholder perf_stress_test calendar_stress_test perf_stress_test_opt calendar_stress_test_opt profile_harness

# A static pattern so objects are explicit prerequisites, not intermediates
# make may leave missing. See tests/Makefile.
$(EXAMPLE_BINS_PATHS): $(OUT)/%: $(OBJ)/%.o
	$(CXX) $(filter %.o,$^) $(LDFLAGS_T) -o $@
	@echo "Built: $(notdir $@)"

# Targets
.PHONY: all run run-3d test clean graphics_example drawing_3d_example headless_validation imm_visual_check on_draw_example text_input_placeholder perf_stress_test calendar_stress_test perf_stress_test_opt calendar_stress_test_opt profile_harness

# Bare names stay usable: `make graphics_example` builds $(OUT)/graphics_example.
$(EXAMPLE_BINS): %: $(OUT)/%

all: $(addprefix $(OUT)/,graphics_example drawing_3d_example headless_validation text_input_placeholder perf_stress_test calendar_stress_test profile_harness)

$(OUT)/graphics_example: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/graphics_example: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/graphics_example: LDFLAGS_T = $(LDFLAGS_RAYLIB)

$(OUT)/drawing_3d_example: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/drawing_3d_example: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/drawing_3d_example: LDFLAGS_T = $(LDFLAGS_RAYLIB)

# Headless validation - compares headless vs windowed rendering output
$(OUT)/headless_validation: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/headless_validation: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/headless_validation: LDFLAGS_T = $(LDFLAGS_RAYLIB)

# Placeholder repro - clicking a hint and typing used to abort the process.
# Backend-free: it drives insert_char directly, so it needs no window and no
# raylib, and runs anywhere.
$(OUT)/text_input_placeholder: CXXFLAGS_T = $(CXXFLAGS) -DAFTER_HOURS_USE_NONE=
$(OUT)/text_input_placeholder: INCLUDES_T = -isystem $(INCLUDE_ROOT) -isystem $(BREW_PREFIX)/include

# imm visual regression - renders imm UI to a hidden window, captures a PNG
$(OUT)/imm_visual_check: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/imm_visual_check: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/imm_visual_check: LDFLAGS_T = $(LDFLAGS_RAYLIB)

# on_draw example - pedagogical demo of with_on_draw_bg / with_on_draw_fg
$(OUT)/on_draw_example: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/on_draw_example: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/on_draw_example: LDFLAGS_T = $(LDFLAGS_RAYLIB)

# Performance stress tests - no raylib dependency
$(OUT)/perf_stress_test: CXXFLAGS_T = $(CXXFLAGS) -DAFTER_HOURS_USE_NONE=

# Calendar layout stress test - full rendering pipeline
$(OUT)/calendar_stress_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/calendar_stress_test: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/calendar_stress_test: LDFLAGS_T = $(LDFLAGS_RAYLIB)

run: graphics_example
	$(OUT)/graphics_example

run-3d: drawing_3d_example
	$(OUT)/drawing_3d_example

test:
	$(MAKE) -C ../tests test

# Optimized profiling builds
$(OBJ)/perf_stress_test_opt.o: perf_stress_test.cpp
	$(AH_EXAMPLE_COMPILE)
$(OUT)/perf_stress_test_opt: CXXFLAGS_T = $(CXXFLAGS_OPT) -DAFTER_HOURS_USE_NONE=

$(OBJ)/calendar_stress_test_opt.o: calendar_stress_test.cpp
	$(AH_EXAMPLE_COMPILE)
$(OUT)/calendar_stress_test_opt: CXXFLAGS_T = $(CXXFLAGS_OPT_RAYLIB)
$(OUT)/calendar_stress_test_opt: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/calendar_stress_test_opt: LDFLAGS_T = $(LDFLAGS_RAYLIB)

$(OUT)/profile_harness: CXXFLAGS_T = $(CXXFLAGS_OPT) -DAFTER_HOURS_USE_NONE=

profile-layout: perf_stress_test_opt
	@echo "Profiling layout benchmark (10s sample)..."
	$(OUT)/perf_stress_test_opt layout &  PERF_PID=$$!; \
	sleep 0.5; \
	sample $$PERF_PID -f profile_layout.txt 2>/dev/null || true; \
	wait $$PERF_PID 2>/dev/null || true
	@echo "Profile saved to profile_layout.txt"

profile-calendar: calendar_stress_test_opt
	@echo "Profiling calendar benchmark (layout-only, 500 frames)..."
	$(OUT)/calendar_stress_test_opt --layout-only --frames=500 --meetings=30 &  PERF_PID=$$!; \
	sleep 0.5; \
	sample $$PERF_PID -f profile_calendar.txt 2>/dev/null || true; \
	wait $$PERF_PID 2>/dev/null || true
	@echo "Profile saved to profile_calendar.txt"

clean:
	rm -f $(addprefix $(OUT)/,graphics_example drawing_3d_example headless_validation text_input_placeholder perf_stress_test calendar_stress_test profile_harness)
	rm -f $(addprefix $(OUT)/,perf_stress_test_opt calendar_stress_test_opt)
	rm -f $(OUT)/imm_visual_check imm_visual_check.png imm_visual_check_batched.png
	rm -f $(OUT)/on_draw_example on_draw_example.png
	rm -f graphics_example_output.png
	rm -f profile_layout.txt profile_calendar.txt
	rm -rf graphics_example_captures/
	rm -rf headless_validation_output/
	rm -rf $(INCLUDE_ROOT)
	rm -f $(addsuffix .d,$(EXAMPLE_BINS_PATHS))
	rm -rf $(addsuffix .dSYM,$(EXAMPLE_BINS_PATHS)) $(OBJ)

-include $(wildcard $(OBJ)/*.d) $(wildcard $(OUT)/*.d)

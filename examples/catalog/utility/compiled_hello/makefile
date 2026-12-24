# make test compares outputs, make compare times. Not common.mk (objects).

ROOT := $(abspath ../../../..)
OUT := $(ROOT)/output/compiled_hello
CXX ?= clang++

RAYLIB_PREFIX ?= $(shell brew --prefix raylib 2>/dev/null)
ifeq ($(strip $(RAYLIB_PREFIX)),)
    RAYLIB_PREFIX := /opt/homebrew/Cellar/raylib/5.5
endif
BREW_PREFIX ?= $(shell brew --prefix 2>/dev/null)
ifeq ($(strip $(BREW_PREFIX)),)
    BREW_PREFIX := /opt/homebrew
endif

# Pin <afterhours/...> to this checkout, not a sibling.
INCLUDE_ROOT := $(OUT)/include
$(shell mkdir -p $(INCLUDE_ROOT) && ln -sfn $(ROOT) $(INCLUDE_ROOT)/afterhours)

# Shared flags; no -O/-g, those differ by mode.
AH_ROOT := $(ROOT)
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := $(OUT)/afterhours
AH_COMMON_FLAGS := -Wall -Wextra -isystem $(INCLUDE_ROOT) \
	-isystem $(ROOT)/vendor -isystem $(BREW_PREFIX)/include \
	-I$(RAYLIB_PREFIX)/include -DFMT_HEADER_ONLY

ifeq ($(shell uname -s),Darwin)
LDFLAGS := $(RAYLIB_PREFIX)/lib/libraylib.a -framework OpenGL \
	-framework CoreFoundation -framework Cocoa -framework IOKit \
	-framework CoreGraphics -framework CoreVideo -framework QuartzCore \
	-framework CoreAudio -lobjc
else
LDFLAGS := -L$(RAYLIB_PREFIX)/lib -lraylib -lGL -lX11 -lEGL
endif

HEADER_ONLY := $(OUT)/hello_header_only
COMPILED := $(OUT)/hello_compiled

.PHONY: all build run test compare clean
all: build
build: $(HEADER_ONLY) $(COMPILED)

include $(ROOT)/tools/afterhours_lib.mk

# -MD, not -MMD, for the isystem reason afterhours_lib.mk gives.
$(OUT)/hello_header_only.o: main.cpp ../../ui/hello/main.cpp afterhours_config.h
	@mkdir -p $(dir $@)
	$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_CONFIG_FLAGS) -O0 -g \
		-MD -MP -MF $@.d -c $< -o $@

$(OUT)/hello_compiled.o: main.cpp ../../ui/hello/main.cpp afterhours_config.h
	@mkdir -p $(dir $@)
	$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g \
		-MD -MP -MF $@.d -c $< -o $@

$(HEADER_ONLY): $(OUT)/hello_header_only.o
	$(CXX) $^ $(LDFLAGS) -o $@

$(COMPILED): $(OUT)/hello_compiled.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)
	$(CXX) $^ $(LDFLAGS) -o $@

run: $(COMPILED)
	AFTERHOURS_TEST_FRAMES=3 $(COMPILED)

test: build
	@AFTERHOURS_TEST_FRAMES=3 $(HEADER_ONLY) > $(OUT)/header_only.txt
	@AFTERHOURS_TEST_FRAMES=3 $(COMPILED) > $(OUT)/compiled.txt
	@diff -u $(OUT)/header_only.txt $(OUT)/compiled.txt
	@cat $(OUT)/compiled.txt
	@echo "compiled hello matches header-only hello"

compare:
	python3 compare_compile_times.py

clean:
	rm -rf $(OUT)

-include $(OUT)/hello_header_only.o.d $(OUT)/hello_compiled.o.d

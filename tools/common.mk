# Shared build for raylib model tools. Include first; the leaf Makefile
# keeps only its targets. ROOT/OUT/FLAGS/LDFLAGS/MODELS come from here.

CXX := clang++
RAYLIB_PREFIX := $(shell brew --prefix raylib 2>/dev/null)
BREW_PREFIX   := $(shell brew --prefix 2>/dev/null)
ROOT := $(realpath ../..)
OUT  := $(ROOT)/output
INCLUDE_ROOT := $(CURDIR)/.afh-include
$(shell mkdir -p $(INCLUDE_ROOT) && ln -sfn $(ROOT) $(INCLUDE_ROOT)/afterhours)

FLAGS := -std=c++20 -Wall -Wextra -Wconversion -O2 -g -DAFTER_HOURS_USE_RAYLIB \
         -DFMT_HEADER_ONLY -isystem $(RAYLIB_PREFIX)/include \
         -isystem $(BREW_PREFIX)/include -isystem $(ROOT)/vendor \
         -isystem $(INCLUDE_ROOT) -MD -MP
LDFLAGS := $(RAYLIB_PREFIX)/lib/libraylib.a -framework OpenGL \
           -framework CoreFoundation -framework Cocoa -framework IOKit \
           -framework CoreGraphics -framework CoreVideo -lobjc

MODELS_DIR := $(ROOT)/examples/catalog/3d
MODELS := $(MODELS_DIR)/tree-large.glb $(wildcard $(MODELS_DIR)/kaykit/*.gltf)

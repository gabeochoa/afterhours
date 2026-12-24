# mesh_decimate: write a low-detail copy of a model by clustering vertices.
#
#   make           build decimate into output/
#   make check     decimate every example model at both of cartographer's
#                  fractions; OBJs land in output/mesh_decimate/

CXX := clang++
RAYLIB_PREFIX := $(shell brew --prefix raylib 2>/dev/null)
BREW_PREFIX   := $(shell brew --prefix 2>/dev/null)
ROOT := $(realpath ../..)
OUT  := $(ROOT)/output
# <afterhours/...> through a symlink to this checkout, included as a system
# header (as examples/Makefile and tests/Makefile do), so library headers'
# own warnings stay out of the tools' build. The tool's own header is included
# by relative path, so its warnings still show.
INCLUDE_ROOT := $(CURDIR)/.afh-include
$(shell mkdir -p $(INCLUDE_ROOT) && ln -sfn $(ROOT) $(INCLUDE_ROOT)/afterhours)
LOW := $(OUT)/mesh_decimate

FLAGS := -std=c++20 -Wall -Wextra -Wconversion -O2 -g -DAFTER_HOURS_USE_RAYLIB \
         -DFMT_HEADER_ONLY -isystem $(RAYLIB_PREFIX)/include \
         -isystem $(BREW_PREFIX)/include -isystem $(ROOT)/vendor \
         -isystem $(INCLUDE_ROOT) -MD -MP
LDFLAGS := $(RAYLIB_PREFIX)/lib/libraylib.a -framework OpenGL \
           -framework CoreFoundation -framework Cocoa -framework IOKit \
           -framework CoreGraphics -framework CoreVideo -lobjc

MODELS_DIR := $(ROOT)/examples/catalog/3d
MODELS := $(MODELS_DIR)/tree-large.glb $(wildcard $(MODELS_DIR)/kaykit/*.gltf)

.PHONY: all check clean

all: $(OUT)/decimate

$(OUT)/decimate: decimate.cpp mesh_decimate.h
	$(CXX) $(FLAGS) -MF $@.d $< $(LDFLAGS) -o $@

check: all
	@mkdir -p $(LOW)
	@for m in $(MODELS); do \
	  n=$$(basename $${m%.*}); \
	  $(OUT)/decimate $$m $(LOW)/$${n}_low --cell-fraction 0.12 || exit 1; \
	  $(OUT)/decimate $$m $(LOW)/$${n}_heavy --cell-fraction 0.35 || exit 1; \
	done

clean:
	rm -rf $(OUT)/decimate $(OUT)/decimate.d $(OUT)/decimate.dSYM $(LOW) $(INCLUDE_ROOT)

-include $(OUT)/decimate.d

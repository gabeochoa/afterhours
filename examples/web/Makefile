# Makefile for the afterhours SOKOL web example.
#
#   make        - native build (macOS/Metal, for quick local testing) -> ./demo
#   make web    - Emscripten/WebGL2, dev profile  -> build/web-dev/index.html
#   make web WEB_PROFILE=release                   -> build/web-release/
#   make serve  - build web, then serve it on :8000
#   make clean  - remove build artifacts
#
# Objects+depfiles+PCH; no Asyncify (sokol drives requestAnimationFrame).

# <afterhours/...> lives under vendor/ ; <sokol/...>,<fontstash/...> under
# vendor/afterhours/vendor/.
INCLUDES := -isystem ../../.. -isystem ../../vendor
CXXFLAGS := -std=c++20

# ---- Native build (macOS, Metal) --------------------------------------------
# The sokol implementation must be compiled as Objective-C++ for Metal.
FRAMEWORKS := -framework Metal -framework MetalKit -framework Cocoa \
    -framework QuartzCore -framework AudioToolbox -framework Foundation

demo: main.cpp sokol_impl.cc
	clang++ $(CXXFLAGS) -DAFTER_HOURS_USE_SOKOL $(INCLUDES) -x objective-c++ -c sokol_impl.cc -o sokol_impl.o
	clang++ $(CXXFLAGS) -DAFTER_HOURS_USE_SOKOL $(INCLUDES) -c main.cpp -o main.o
	clang++ main.o sokol_impl.o $(FRAMEWORKS) -o demo

# ---- Web build (Emscripten, WebGL2) -----------------------------------------
WEB_PROFILE ?= dev
WEB_PCH ?= 1
WEB_CACHE ?= none
PYTHON3 ?= python3

ifneq ($(filter-out dev release,$(WEB_PROFILE)),)
$(error WEB_PROFILE is "$(WEB_PROFILE)"; use dev or release)
endif
ifneq ($(filter-out none ccache,$(WEB_CACHE)),)
$(error WEB_CACHE is "$(WEB_CACHE)"; use none or ccache)
endif

# One directory per profile, so switching never reads the other one's objects.
WEB_BUILD := build/web-$(WEB_PROFILE)
ifeq ($(WEB_PROFILE),dev)
WEB_PROFILE_FLAGS ?= -O1 -gline-tables-only
else
WEB_PROFILE_FLAGS ?= -O2 -DNDEBUG
endif

# Config on command line, where a PCH can see it.
WEB_FLAGS := $(CXXFLAGS) -DAFTER_HOURS_USE_SOKOL= \
	-DAFTERHOURS_SINGLE_RENDER_PASS= $(INCLUDES) $(WEB_PROFILE_FLAGS)

# ccache wraps em++'s clang; sloppiness lets it cache PCH TUs.
ifeq ($(WEB_CACHE),ccache)
export EM_COMPILER_WRAPPER := ccache
CCACHE_SLOPPINESS ?= pch_defines,time_macros,include_file_mtime,include_file_ctime
CCACHE_BASEDIR ?= $(HOME)
CCACHE_MAXSIZE ?= 50G
export CCACHE_SLOPPINESS CCACHE_BASEDIR CCACHE_MAXSIZE
endif

WEB_COMPILE_PREFIX :=
ifneq ($(WEB_PCH),0)
WEB_COMPILE_PREFIX := $(PYTHON3) ../../tools/ah_compile.py \
	--pch-dir $(WEB_BUILD)/pch --allow-optimised --
endif

WEB_OBJECTS := $(WEB_BUILD)/main.o $(WEB_BUILD)/sokol_impl.o

# sokol_impl.cc stays plain (SOKOL_IMPL); -MD, not -MMD (-isystem).
$(WEB_BUILD)/main.o: main.cpp
$(WEB_BUILD)/sokol_impl.o: sokol_impl.cc
$(WEB_OBJECTS):
	@mkdir -p $(dir $@)
	$(WEB_COMPILE_PREFIX) em++ $(WEB_FLAGS) -MD -MP -MF $@.d -c $< -o $@

$(WEB_BUILD)/index.html: $(WEB_OBJECTS)
	em++ $(WEB_FLAGS) $(WEB_OBJECTS) \
	    -sUSE_WEBGL2=1 -sFULL_ES3=1 -sALLOW_MEMORY_GROWTH=1 -o $@
	@echo "Web build: $@ ($(WEB_PROFILE), callback loop, no asyncify)"

web: $(WEB_BUILD)/index.html

serve: web
	@echo "Serving http://localhost:8000/index.html  (ctrl-c to stop)"
	@cd $(WEB_BUILD) && python3 -m http.server 8000

clean:
	rm -rf build
	rm -f demo main.o sokol_impl.o index.html index.js index.wasm

.PHONY: web serve clean

-include $(addsuffix .d,$(WEB_OBJECTS))

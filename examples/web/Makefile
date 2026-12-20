# Makefile for the afterhours SOKOL web example.
#
#   make        - native build (macOS/Metal, for quick local testing) -> ./demo
#   make web    - Emscripten/WebGL2 build, zipped            -> output/web/
#   make web-test - build it, then boot it in headless Chrome
#   make clean  - remove build artifacts
#
# Sokol targets WebGL natively, so the web build needs nothing but the
# Emscripten SDK (see README). It goes through tools/web.mk, the way a game
# would, which is also what keeps that file honest.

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
WEB_BACKEND := sokol
WEB_NAME := sokol_demo
WEB_SRCS := main.cpp sokol_impl.cc
WEB_RESOURCES_DIR :=
include ../../tools/web.mk

clean:
	rm -f demo main.o sokol_impl.o
	rm -rf output

.PHONY: clean

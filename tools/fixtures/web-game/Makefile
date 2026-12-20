# A small raylib game-shaped consumer of tools/web.mk: four UI files, a file
# that reads JSON, yyjson in C, files.cpp and one resource. It exists so the
# web glue can be built the way a game builds it, which nothing in this repo
# did. Needs an Emscripten SDK and a raylib source checkout:
#
#   make web RAYLIB_WEB_SRC=/path/to/raylib
#   make web-build WEB_PROFILE=dev RAYLIB_WEB_SRC=/path/to/raylib
#   make web-build WEB_LOOP=callback RAYLIB_WEB_SRC=/path/to/raylib

AFTERHOURS_ROOT := $(realpath ../../..)
BREW_PREFIX ?= $(shell brew --prefix 2>/dev/null)
ifeq ($(strip $(BREW_PREFIX)),)
BREW_PREFIX := /opt/homebrew
endif

# Games vendor afterhours. This fixture lives inside it, so it links the
# checkout into the place a game would have it rather than spelling a
# different include arrangement from every real consumer.
$(shell mkdir -p vendor && ln -sfn $(AFTERHOURS_ROOT) vendor/afterhours)

WEB_NAME := WebFixture
WEB_TITLE := Web Fixture
WEB_SRCS := src/main.cpp src/hud.cpp src/settings.cpp src/menu.cpp \
    src/save.cpp vendor/afterhours/src/plugins/files.cpp \
    vendor/afterhours/vendor/yyjson/yyjson.c
WEB_INCLUDES := -isystem vendor -isystem vendor/afterhours/vendor \
    -isystem $(BREW_PREFIX)/include -Isrc -I$(RAYLIB_WEB_SRC)/src
OBJ_DIR := ./output

.DEFAULT_GOAL := web-build
include ../../web.mk

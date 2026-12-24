# web.mk fixture; needs Emscripten + raylib: make web RAYLIB_WEB_SRC=...

AFTERHOURS_ROOT := $(realpath ../../..)
BREW_PREFIX ?= $(shell brew --prefix 2>/dev/null)
ifeq ($(strip $(BREW_PREFIX)),)
BREW_PREFIX := /opt/homebrew
endif

# Link afterhours where a game vendors it.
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

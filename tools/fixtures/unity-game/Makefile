# A small game-shaped consumer of tools/afterhours.mk: seven UI files, two
# ECS files, one plain file and the files implementation object. It exists so
# CI can build the glue the way a game does, loose and in unity groups, and
# compare what the two programs print.
#
#   make                                  development: one object per file
#   make AH_UNITY=ci                      clean-build groups
#   make AH_UNITY=release AH_OPT=-O2 AH_DEBUG=line
#
# Each spelling gets its own build directory unless AH_BUILD_DIR says
# otherwise, so the three can sit beside each other.

AH_BACKEND := none
AH_SRCS := src/main.cpp src/hud.cpp src/settings.cpp src/menu.cpp \
    src/inventory.cpp src/map.cpp src/dialogue.cpp
AH_ECS_SRCS := src/sim.cpp src/combat.cpp
AH_NO_PCH_SRCS := src/text.cpp
AH_IMPL := files
AH_UNITY ?= off
AH_UNITY_SIZE ?= 4
AH_BUILD_DIR ?= build/$(AH_UNITY)

.DEFAULT_GOAL := all

include ../../afterhours.mk

all: $(AH_BUILD_DIR)/game

$(AH_BUILD_DIR)/game: $(AH_OBJECTS)
	$(CXX) $^ -o $@

.PHONY: all run clean
run: $(AH_BUILD_DIR)/game
	./$(AH_BUILD_DIR)/game

clean:
	rm -rf build

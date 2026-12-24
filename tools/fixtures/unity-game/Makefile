# CI fixture for afterhours.mk: loose vs AH_UNITY=ci|release, own build dirs.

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

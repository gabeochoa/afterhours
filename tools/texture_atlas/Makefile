# texture_atlas: pack a folder of PNGs into a sheet and a region manifest.
#
#   make        build output/texture_atlas
#   make clean

CXX := clang++
CC := clang
BREW_PREFIX := $(shell brew --prefix 2>/dev/null)
ifeq ($(BREW_PREFIX),)
    BREW_PREFIX := /opt/homebrew
endif
ROOT := $(realpath ../..)
OUT  := $(ROOT)/output
INCLUDE_ROOT := $(CURDIR)/.afh-include
$(shell mkdir -p $(INCLUDE_ROOT) $(OUT) && ln -sfn $(ROOT) $(INCLUDE_ROOT)/afterhours)

FLAGS := -std=c++20 -Wall -Wextra -O2 -g \
         -isystem $(BREW_PREFIX)/include -isystem $(ROOT)/vendor \
         -isystem $(INCLUDE_ROOT) -MD -MP

.PHONY: all clean

all: $(OUT)/texture_atlas

$(OUT)/yyjson.o: $(ROOT)/vendor/yyjson/yyjson.c $(ROOT)/vendor/yyjson/yyjson.h
	$(CC) -std=c99 -Wall -Wextra -O2 -c $< -o $@

$(OUT)/texture_atlas: texture_atlas.cpp $(OUT)/yyjson.o
	$(CXX) $(FLAGS) -MF $@.d $(filter %.cpp %.o,$^) -o $@

clean:
	rm -rf $(OUT)/texture_atlas $(OUT)/texture_atlas.d $(OUT)/texture_atlas.dSYM $(INCLUDE_ROOT)

-include $(OUT)/texture_atlas.d

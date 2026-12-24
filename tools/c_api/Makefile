# Build libafterhours_c.a, and a C program that links it.
#
#   make -C tools/c_api
#   make -C tools/c_api RAYLIB_PREFIX=/path/to/raylib BUILD_DIR=/tmp/ah-c
#
# The archive holds one object, because the facade is one translation
# unit on purpose. That's the unit that registers the graphics backend
# and includes files.cpp, so a consumer shouldn't compile either of
# those separately. Everything a game needs to know is the include
# path for src/afterhours_c.h and the link line at the bottom of this
# file, in that order.

AH_ROOT := $(abspath ../..)
BUILD_DIR ?= build
CXX ?= clang++
CC ?= cc
AR ?= ar
OPTFLAGS ?= -O2

RAYLIB_PREFIX := $(shell brew --prefix raylib 2>/dev/null)
ifeq ($(RAYLIB_PREFIX),)
    RAYLIB_PREFIX := /opt/homebrew/Cellar/raylib/5.5
endif
BREW_PREFIX := $(shell brew --prefix 2>/dev/null)
ifeq ($(BREW_PREFIX),)
    BREW_PREFIX := /opt/homebrew
endif

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
    # The C program links with cc, so libc++ is named rather than
    # arriving as a side effect of the C++ driver.
    PLATFORM_LIBS := -lc++ -framework OpenGL -framework CoreFoundation \
        -framework Cocoa -framework IOKit -framework CoreGraphics \
        -framework CoreVideo -framework QuartzCore -framework CoreAudio -lobjc
    RAYLIB_LIB := $(RAYLIB_PREFIX)/lib/libraylib.a
else ifeq ($(UNAME_S),Linux)
    PLATFORM_LIBS := -lstdc++ -lGL -lX11 -lEGL -lm -ldl -lpthread
    RAYLIB_LIB := -L$(RAYLIB_PREFIX)/lib -lraylib
else
    $(error the C archive recipe covers macOS and Linux; Windows needs its own backend unit)
endif

LIB := $(BUILD_DIR)/libafterhours_c.a
EXAMPLE := $(BUILD_DIR)/c_api_example

.PHONY: all lib example check clean
all: example
lib: $(LIB)
example: $(EXAMPLE)

check: $(EXAMPLE)
	./$(EXAMPLE)

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/afterhours_c.o: $(AH_ROOT)/src/afterhours_c.cpp \
		$(AH_ROOT)/src/afterhours_c.h | $(BUILD_DIR)
	$(CXX) -std=c++20 -Wall -Wextra $(OPTFLAGS) -DAFTER_HOURS_USE_RAYLIB \
		-I$(RAYLIB_PREFIX)/include -isystem $(AH_ROOT)/vendor \
		-isystem $(BREW_PREFIX)/include -MD -MP -c $< -o $@

$(LIB): $(BUILD_DIR)/afterhours_c.o
	$(AR) rcs $@ $^

$(BUILD_DIR)/example.o: example.c $(AH_ROOT)/src/afterhours_c.h | $(BUILD_DIR)
	$(CC) -std=c11 -Wall -Wextra -Wpedantic -Werror $(OPTFLAGS) -c $< -o $@

# Link order matters for static archives: the program, then the
# facade that answers it, then raylib, then the platform.
$(EXAMPLE): $(BUILD_DIR)/example.o $(LIB)
	$(CC) $(BUILD_DIR)/example.o $(LIB) $(RAYLIB_LIB) $(PLATFORM_LIBS) -o $@

clean:
	rm -rf $(BUILD_DIR)

-include $(BUILD_DIR)/afterhours_c.d

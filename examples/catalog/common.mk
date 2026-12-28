# Shared build for catalog examples. Include LAST -- this file defines the
# targets, so a leaf sets its variables first and then includes:
#
#   NAME = basic
#   include ../../common.mk
#
# Knobs a leaf can set before including:
#   NAME        binary name, minus .exe   (default: the directory name)
#   SRCS        sources                   (default: main.cpp)
#   EXTRA_FLAGS appended to FLAGS         (e.g. -O3, -DAFTER_HOURS_USE_RAYLIB)
#   LDFLAGS     link flags                (e.g. raylib)
#   CXX         compiler                  (default: clang++)
#   TEST_TARGET target `test` runs        (default: run, or e2e when the leaf
#                                        sets .DEFAULT_GOAL := e2e)
#   NO_DEFAULT_TEST=1  leaf defines its own `test:` after the include
#
# Extra targets go after the include; `all` stays the default goal because it
# is the first target defined here.

# Derived from MAKEFILE_LIST so an example that moves category keeps working.
ROOT := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))../..)
OUT  := $(ROOT)/output
$(shell mkdir -p $(OUT))

CXX  ?= clang++
NAME ?= $(notdir $(CURDIR))
SRCS ?= main.cpp

EXE := $(OUT)/$(NAME).exe

include $(ROOT)/tools/build_common.mk

# Pin <afterhours/...> to this checkout (build_common.mk).
AFH_INCLUDE := $(ROOT)/examples/catalog/.afh-include
$(call ah_pin_include,$(AFH_INCLUDE),$(ROOT))

# -MD, not -MMD: vendor headers arrive via -isystem, and -MMD omits system
# headers by definition, so dependency tracking would silently cover nothing.
# $(ROOT)/vendor is magic_enum/fmt.
# -MF is not optional here. Left to itself, -MD names the dep file after the
# output with its extension replaced, so `-o foo.exe` writes foo.d -- not
# foo.exe.d, which is what the -include below looks for. The result compiles
# and looks healthy while tracking nothing: editing a header rebuilds nothing
# and you test a stale binary.
FLAGS = -std=c++23 -Wall -Wextra -Wpedantic -Wuninitialized -Wshadow \
        -Wconversion -g -isystem $(ROOT)/vendor -isystem $(BREW_PREFIX)/include \
        -isystem $(AFH_INCLUDE) -DFMT_HEADER_ONLY -MD -MP -MF $(EXE).d $(EXTRA_FLAGS)

.PHONY: all build run clean test

all: run

# Compile without running, for CI and for sweeping the catalog.
build: $(EXE)

run: $(EXE)
	@$(EXE)

$(EXE): $(SRCS)
	$(CXX) $(FLAGS) $(SRCS) $(LDFLAGS) -o $@

clean:
	rm -rf $(EXE) $(EXE).d $(EXE).dSYM

# Standard test entry point: `make -C <example> test` builds and runs the
# example as a self-verifying test. The prerequisite is resolved after the
# whole leaf makefile has been read (secondary expansion), so a leaf that
# sets `.DEFAULT_GOAL := e2e` after the include tests through its `e2e`
# target, and a leaf may point TEST_TARGET at a custom bounded target.
# A leaf with a fully custom test recipe sets NO_DEFAULT_TEST=1 before the
# include and defines its own `test:` afterwards.
TEST_TARGET ?= run
TEST_PREREQ = $(if $(filter e2e,$(.DEFAULT_GOAL)),e2e,$(TEST_TARGET))
ifndef NO_DEFAULT_TEST
.SECONDEXPANSION:
test: $$(TEST_PREREQ)
endif

-include $(EXE).d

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

# Make's default CXX is c++; ?= would not replace it.
ifeq ($(origin CXX),default)
CXX := clang++
endif
NAME ?= $(notdir $(CURDIR))
SRCS ?= main.cpp

EXE := $(OUT)/$(NAME).exe

BREW_PREFIX ?= $(shell brew --prefix 2>/dev/null)
ifeq ($(strip $(BREW_PREFIX)),)
    BREW_PREFIX := /opt/homebrew
endif

# Respect a RAYLIB_PREFIX from the environment/CLI or the leaf; otherwise ask
# brew, otherwise the classic Apple-Silicon Cellar path. Works the same with
# /opt/homebrew and a per-user ~/homebrew.
RAYLIB_PREFIX ?= $(shell brew --prefix raylib 2>/dev/null)
ifeq ($(strip $(RAYLIB_PREFIX)),)
    RAYLIB_PREFIX := /opt/homebrew/Cellar/raylib/5.5
endif

# Pin <afterhours/...> to THIS checkout regardless of the directory's name.
# A bare `-isystem $(ROOT)/..` resolves <afterhours/...> to the *parent* of
# the checkout dir, which only works when the checkout is literally named
# `afterhours`; in any other clone it silently picks up a sibling checkout
# (or fails outright). Same pattern as examples/Makefile: a private include
# dir holding a symlink named exactly `afterhours` -> this checkout root.
# One for the whole repo, so tests and examples with the same flags share a PCH.
AFH_INCLUDE := $(OUT)/.afh-include
$(shell mkdir -p $(AFH_INCLUDE) && ln -sfn $(ROOT) $(AFH_INCLUDE)/afterhours)

# -MD, not -MMD: vendor headers arrive via -isystem, and -MMD omits system
# headers by definition, so dependency tracking would silently cover nothing.
# $(ROOT)/vendor is magic_enum/fmt.
# -MF per object: -MD alone writes one .d for a multi-source command.
AH_BASE_FLAGS = -std=c++23 -Wall -Wextra -Wpedantic -Wuninitialized -Wshadow \
        -Wconversion -g -isystem $(ROOT)/vendor -isystem $(BREW_PREFIX)/include \
        -isystem $(AFH_INCLUDE) -DFMT_HEADER_ONLY
FLAGS = $(AH_BASE_FLAGS) -MD -MP $(EXTRA_FLAGS)

# AH_PCH=0 disables PCH; ah_compile.py locks shared objects/PCHs.
PYTHON3 ?= python3
AH_COMPILE := $(PYTHON3) $(ROOT)/tools/ah_compile.py --pch-dir $(OUT)/pch
AH_OBJDIR := $(OUT)/obj/catalog/$(NAME)
AH_IMPLDIR := $(OUT)/obj/catalog-impl

# Impl sources stay in SRCS but build shared; fixture paths aren't config.
AH_MAIN_SRCS := $(filter-out %/files.cpp %/settings.cpp %/sokol_impl.cc %/yyjson.c,$(SRCS))
AH_OBJECTS := $(addprefix $(AH_OBJDIR)/,$(addsuffix .o,$(basename $(notdir $(AH_MAIN_SRCS)))))
ifneq ($(filter -DAFTER_HOURS_USE_SOKOL%,$(EXTRA_FLAGS)),)
AH_IMPL_BACKEND := sokol
AH_IMPL_FLAGS := -DAFTER_HOURS_USE_SOKOL -x objective-c++
else ifneq ($(filter -DAFTER_HOURS_USE_NONE%,$(EXTRA_FLAGS)),)
AH_IMPL_BACKEND := none
AH_IMPL_FLAGS := -DAFTER_HOURS_USE_NONE
else ifneq ($(filter -DAFTER_HOURS_USE_PSX%,$(EXTRA_FLAGS)),)
AH_IMPL_BACKEND := psx
AH_IMPL_FLAGS := -DAFTER_HOURS_USE_PSX
else
AH_IMPL_BACKEND := raylib
AH_IMPL_FLAGS := -DAFTER_HOURS_USE_RAYLIB -isystem $(RAYLIB_PREFIX)/include
endif
AH_IMPL_OBJECTS := \
    $(if $(filter %/files.cpp,$(SRCS)),$(AH_IMPLDIR)/files-$(AH_IMPL_BACKEND).o) \
    $(if $(filter %/settings.cpp,$(SRCS)),$(AH_IMPLDIR)/settings-$(AH_IMPL_BACKEND).o) \
    $(if $(filter %/sokol_impl.cc,$(SRCS)),$(AH_IMPLDIR)/sokol_impl.o) \
    $(if $(filter %/yyjson.c,$(SRCS)),$(AH_IMPLDIR)/yyjson.o)

.PHONY: all build run clean test

all: run

# Compile without running, for CI and for sweeping the catalog.
build: $(EXE)

run: $(EXE)
	@$(EXE)

# Objects are the point, not intermediates make may delete after linking.
.SECONDARY:

$(AH_OBJDIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(AH_COMPILE) -- $(CXX) $(FLAGS) -MF $@.d -c $< -o $@

define AH_CATALOG_IMPL
	@mkdir -p $(dir $@)
	$(AH_COMPILE) --no-pch --shared --depends $(ROOT)/examples/catalog/common.mk -- $(CXX) $(AH_BASE_FLAGS) -MD -MP -MF $@.d $(AH_IMPL_FLAGS) -c $< -o $@
endef

# Object name carries the backend; AH_IMPL_FLAGS is this leaf's.
$(AH_IMPLDIR)/files-$(AH_IMPL_BACKEND).o: $(ROOT)/src/plugins/files.cpp
	$(AH_CATALOG_IMPL)

$(AH_IMPLDIR)/settings-$(AH_IMPL_BACKEND).o: $(ROOT)/src/plugins/settings.cpp
	$(AH_CATALOG_IMPL)

$(AH_IMPLDIR)/sokol_impl.o: $(ROOT)/examples/web/sokol_impl.cc
	$(AH_CATALOG_IMPL)

$(AH_IMPLDIR)/yyjson.o: $(ROOT)/vendor/yyjson/yyjson.c $(ROOT)/vendor/yyjson/yyjson.h
	@mkdir -p $(dir $@)
	$(AH_COMPILE) --no-pch --shared --depends $(ROOT)/examples/catalog/common.mk -- $(CC) -std=c99 -Wall -Wextra -g -MD -MP -MF $@.d -c $< -o $@

$(EXE): $(AH_OBJECTS) $(AH_IMPL_OBJECTS)
	$(CXX) $(AH_OBJECTS) $(AH_IMPL_OBJECTS) $(LDFLAGS) -o $@

clean:
	rm -rf $(EXE) $(EXE).d $(EXE).dSYM $(AH_OBJDIR)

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

-include $(wildcard $(AH_OBJDIR)/*.d) $(addsuffix .d,$(AH_IMPL_OBJECTS)) $(EXE).d

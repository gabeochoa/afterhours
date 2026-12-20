# The optional static library, built inside the game that uses it.
#
#   AH_CONFIG       := afterhours_config.h
#   AH_BUILD_DIR    := build/afterhours
#   AH_COMMON_FLAGS := -Ivendor -isystem vendor/afterhours/vendor \
#                      -I$(RAYLIB_INCLUDE) -DFMT_HEADER_ONLY
#   all: game
#   include vendor/afterhours/tools/afterhours_lib.mk
#
#   game.o: game.cpp
#       $(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) \
#           -O0 -g -MD -MP -c $< -o $@
#   game: game.o $(AH_CONFIG_CHECK_OBJ) $(AH_LIB)
#       $(CXX) $^ $(LDFLAGS) -o $@
#
# Include it after your default target, as above, or the archive becomes
# the default goal. AH_COMMON_FLAGS is the point of the exercise: include
# paths, defines, target and sysroot are written once and given to both
# sides, so the library and the game cannot be built for different
# configs by accident. Optimisation and debug level are deliberately not
# in it. Library objects are -O2 -gline-tables-only, the game stays at
# whatever it chose, and NDEBUG belongs in AH_COMMON_FLAGS because it
# changes bodies and the fingerprint says so.
#
# Inputs, all optional but AH_COMMON_FLAGS in practice:
#   AH_ROOT          afterhours root (default: this file's parent)
#   AH_CONFIG        the game's afterhours_config.h, as a path
#   AH_BUILD_DIR     where objects, dep files and the archive go
#   AH_LIB_GROUPS    groups to build (default: every group in the list)
#   AH_COMMON_FLAGS  includes, defines, target: C and C++, game and library
#   AH_CXXFLAGS      C++ only (default: -std=c++20)
#   AH_CFLAGS        C only (default: -std=c99)
#   AH_LIB_OPTFLAGS  library optimisation and debug level
#   AH_TARGET_OS     uname -s by default; set it when cross compiling, so
#                    .mm units are skipped for a target that is not Apple
#   CXX, CC, AR      as usual
#
# Outputs: AH_LIB, AH_CONFIG_CHECK_OBJ, AH_COMPILED_FLAGS, AH_CONFIG_FLAGS
# (the config without AH_COMPILED, for a header-only build of the same
# game) and AH_LIB_SOURCES.
#
# This is the library half of the build glue only. PCH, cache, debug
# profiles and a game's own objects are tools/afterhours.mk, and the two
# compose in that order: put -DAH_COMPILED=1 and the user config in
# AH_DEFINES so the PCH and the game units see them, include
# afterhours.mk, then this file, which adopts AH_COMPILE_FLAGS as
# AH_COMMON_FLAGS and the cached compilers with it. Its -O0 and debug
# level are in those flags and the library's own come after them, where
# clang takes the last one. Link $(AH_OBJECTS) $(AH_CONFIG_CHECK_OBJ)
# $(AH_LIB).

AH_LIB_MK_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
AH_ROOT ?= $(abspath $(AH_LIB_MK_DIR)..)
AH_BUILD_DIR ?= build/afterhours
AH_CXXFLAGS ?= -std=c++20 -Wall -Wextra
AH_CFLAGS ?= -std=c99
AH_LIB_OPTFLAGS ?= -O2 -gline-tables-only
AH_TARGET_OS ?= $(shell uname -s)
AH_LIB_MANIFEST ?= $(AH_ROOT)/tools/afterhours_lib_sources.txt
AR ?= ar

# tools/afterhours.mk, when it was included first, has already worked out
# the includes, defines, backend and cached compiler for this game.
AH_COMMON_FLAGS ?= $(AH_COMPILE_FLAGS)
AH_LIB_CXX := $(if $(strip $(AH_CXX)),$(AH_CXX),$(CXX))
AH_LIB_CC := $(if $(strip $(AH_CC)),$(AH_CC),$(CC))

# The config file, as an include the library units can find from anywhere.
# AH_CONFIG is a path in the game's tree; what the compiler gets is its
# directory on the include path and its name in the define.
ifeq ($(strip $(AH_CONFIG)),)
AH_CONFIG_FLAGS :=
AH_CONFIG_FILE :=
else
AH_CONFIG_FILE := $(abspath $(AH_CONFIG))
ifeq ($(wildcard $(AH_CONFIG_FILE)),)
$(error AH_CONFIG is $(AH_CONFIG), which does not exist)
endif
AH_CONFIG_FLAGS := -I$(dir $(AH_CONFIG_FILE)) \
	-DAFTER_HOURS_USER_CONFIG='"$(notdir $(AH_CONFIG_FILE))"'
endif

AH_COMPILED_FLAGS := -DAH_COMPILED=1 $(AH_CONFIG_FLAGS)

# The source list, read rather than repeated. Rows are "<group> <source>".
AH_LIB_ROWS := $(shell awk 'NF == 2 && $$1 !~ /^\#/ { print $$1 ":" $$2 }' \
	$(AH_LIB_MANIFEST))
ifeq ($(strip $(AH_LIB_ROWS)),)
$(error no library units in $(AH_LIB_MANIFEST))
endif
AH_LIB_ALL_GROUPS := $(sort $(foreach row,$(AH_LIB_ROWS),$(firstword $(subst :, ,$(row)))))

ifeq ($(strip $(AH_LIB_GROUPS)),)
AH_LIB_GROUPS := $(AH_LIB_ALL_GROUPS)
endif
ifeq ($(strip $(AH_LIB_GROUPS)),all)
AH_LIB_GROUPS := $(AH_LIB_ALL_GROUPS)
endif
AH_LIB_UNKNOWN_GROUPS := $(filter-out $(AH_LIB_ALL_GROUPS),$(AH_LIB_GROUPS))
ifneq ($(strip $(AH_LIB_UNKNOWN_GROUPS)),)
$(error AH_LIB_GROUPS names $(AH_LIB_UNKNOWN_GROUPS), and $(AH_LIB_MANIFEST) has $(AH_LIB_ALL_GROUPS))
endif

AH_LIB_SOURCES := $(foreach group,$(AH_LIB_GROUPS),\
	$(patsubst $(group):%,%,$(filter $(group):%,$(AH_LIB_ROWS))))
ifneq ($(AH_TARGET_OS),Darwin)
AH_LIB_SOURCES := $(filter-out %.mm,$(AH_LIB_SOURCES))
endif

# The fingerprint unit is in core, and a build without it is a build with
# no check. Say so here rather than at link time in a game file.
ifeq ($(filter src/lib/config_fingerprint.cpp,$(AH_LIB_SOURCES)),)
$(error AH_LIB_GROUPS=$(AH_LIB_GROUPS) leaves out the config fingerprint; core is not optional)
endif

AH_LIB_OBJS := $(addprefix $(AH_BUILD_DIR)/obj/,$(addsuffix .o,$(AH_LIB_SOURCES)))
AH_LIB := $(AH_BUILD_DIR)/libafterhours.a
AH_CONFIG_CHECK_OBJ := $(AH_BUILD_DIR)/config_check.o
AH_LIB_FLAGS_STAMP := $(AH_BUILD_DIR)/flags.txt

# Make cannot see a command line change. Without this, changing a -D in
# AH_COMMON_FLAGS leaves the old objects in place and the fingerprint
# correctly refuses to link a library nobody asked it to rebuild. The
# config file itself is a prerequisite and a dep file entry, so editing it
# needs no stamp.
export AH_LIB_FLAGS_CONTENT := CXX=$(AH_LIB_CXX) CC=$(AH_LIB_CC) COMMON=$(AH_COMMON_FLAGS) CXXFLAGS=$(AH_CXXFLAGS) CFLAGS=$(AH_CFLAGS) COMPILED=$(AH_COMPILED_FLAGS) OPT=$(AH_LIB_OPTFLAGS) TARGET=$(AH_TARGET_OS) ROOT=$(AH_ROOT)

$(AH_LIB_FLAGS_STAMP): AH_LIB_FORCE
	@mkdir -p $(dir $@)
	@printf '%s\n' "$$AH_LIB_FLAGS_CONTENT" > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp

.PHONY: AH_LIB_FORCE afterhours-lib
AH_LIB_FORCE:

afterhours-lib: $(AH_LIB)

# -MD, not -MMD: afterhours arrives through -isystem in most games, and
# -MMD omits system headers by definition, which is dependency tracking
# that silently covers nothing.
AH_LIB_COMPILE = mkdir -p $(dir $@) && $(1) $(AH_COMMON_FLAGS) $(2) \
	$(AH_COMPILED_FLAGS) $(AH_LIB_OPTFLAGS) -MD -MP -MF $@.d -c $< -o $@

$(AH_BUILD_DIR)/obj/%.cpp.o: $(AH_ROOT)/%.cpp $(AH_LIB_FLAGS_STAMP) $(AH_CONFIG_FILE)
	$(call AH_LIB_COMPILE,$(AH_LIB_CXX),$(AH_CXXFLAGS))

$(AH_BUILD_DIR)/obj/%.cc.o: $(AH_ROOT)/%.cc $(AH_LIB_FLAGS_STAMP) $(AH_CONFIG_FILE)
	$(call AH_LIB_COMPILE,$(AH_LIB_CXX),$(AH_CXXFLAGS))

$(AH_BUILD_DIR)/obj/%.mm.o: $(AH_ROOT)/%.mm $(AH_LIB_FLAGS_STAMP) $(AH_CONFIG_FILE)
	$(call AH_LIB_COMPILE,$(AH_LIB_CXX),$(AH_CXXFLAGS) -x objective-c++)

$(AH_BUILD_DIR)/obj/%.c.o: $(AH_ROOT)/%.c $(AH_LIB_FLAGS_STAMP) $(AH_CONFIG_FILE)
	$(call AH_LIB_COMPILE,$(AH_LIB_CC),$(AH_CFLAGS))

# Game flags, not library flags: this unit is the game's side of the
# fingerprint, and -O0 is what the game it stands for is built at.
$(AH_CONFIG_CHECK_OBJ): $(AH_ROOT)/src/lib/config_check.cpp \
		$(AH_LIB_FLAGS_STAMP) $(AH_CONFIG_FILE)
	@mkdir -p $(dir $@)
	$(AH_LIB_CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 \
		-MD -MP -MF $@.d -c $< -o $@

# Removed first, so a unit that leaves the list leaves the archive too.
$(AH_LIB): $(AH_LIB_OBJS) $(AH_LIB_MANIFEST)
	@mkdir -p $(dir $@)
	rm -f $@
	$(AR) rcs $@ $(AH_LIB_OBJS)

-include $(addsuffix .d,$(AH_LIB_OBJS)) $(AH_CONFIG_CHECK_OBJ).d

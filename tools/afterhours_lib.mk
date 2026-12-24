# Static library in-game. Include after default target; docs/compiled_mode.md.

AH_LIB_MK_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))
AH_ROOT ?= $(abspath $(AH_LIB_MK_DIR)..)
AH_BUILD_DIR ?= build/afterhours
AH_CXXFLAGS ?= -std=c++20 -Wall -Wextra
AH_CFLAGS ?= -std=c99
AH_LIB_OPTFLAGS ?= -O2 -gline-tables-only
AH_TARGET_OS ?= $(shell uname -s)
AH_LIB_MANIFEST ?= $(AH_ROOT)/tools/afterhours_lib_sources.txt
AR ?= ar

# afterhours.mk first already worked these out.
AH_COMMON_FLAGS ?= $(AH_COMPILE_FLAGS)
AH_LIB_CXX := $(if $(strip $(AH_CXX)),$(AH_CXX),$(CXX))
AH_LIB_CC := $(if $(strip $(AH_CC)),$(AH_CC),$(CC))

# Config directory on include path, name in define.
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
AH_LIB_UNKNOWN_GROUPS := $(filter-out $(AH_LIB_ALL_GROUPS),$(AH_LIB_GROUPS))
ifneq ($(strip $(AH_LIB_UNKNOWN_GROUPS)),)
$(error AH_LIB_GROUPS names $(AH_LIB_UNKNOWN_GROUPS), and $(AH_LIB_MANIFEST) has $(AH_LIB_ALL_GROUPS))
endif

AH_LIB_SOURCES := $(foreach group,$(AH_LIB_GROUPS),\
	$(patsubst $(group):%,%,$(filter $(group):%,$(AH_LIB_ROWS))))
ifneq ($(AH_TARGET_OS),Darwin)
AH_LIB_SOURCES := $(filter-out %.mm,$(AH_LIB_SOURCES))
endif

# No fingerprint unit = no check; say so here.
ifeq ($(filter src/lib/config_fingerprint.cpp,$(AH_LIB_SOURCES)),)
$(error AH_LIB_GROUPS=$(AH_LIB_GROUPS) leaves out the config fingerprint; core is not optional)
endif

AH_LIB_OBJS := $(addprefix $(AH_BUILD_DIR)/obj/,$(addsuffix .o,$(AH_LIB_SOURCES)))
AH_LIB := $(AH_BUILD_DIR)/libafterhours.a
AH_CONFIG_CHECK_OBJ := $(AH_BUILD_DIR)/config_check.o
AH_LIB_FLAGS_STAMP := $(AH_BUILD_DIR)/flags.txt

# Flags stamp: make can't see -D changes.
export AH_LIB_FLAGS_CONTENT := CXX=$(AH_LIB_CXX) CC=$(AH_LIB_CC) COMMON=$(AH_COMMON_FLAGS) CXXFLAGS=$(AH_CXXFLAGS) CFLAGS=$(AH_CFLAGS) COMPILED=$(AH_COMPILED_FLAGS) OPT=$(AH_LIB_OPTFLAGS) TARGET=$(AH_TARGET_OS) ROOT=$(AH_ROOT)

$(AH_LIB_FLAGS_STAMP): AH_LIB_FORCE
	@mkdir -p $(dir $@)
	@printf '%s\n' "$$AH_LIB_FLAGS_CONTENT" > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp

.PHONY: AH_LIB_FORCE afterhours-lib
AH_LIB_FORCE:

afterhours-lib: $(AH_LIB)

# -MD, not -MMD: -isystem headers are omitted by -MMD.
AH_LIB_COMPILE = mkdir -p $(dir $@) && $(1) $(AH_COMMON_FLAGS) $(2) \
	$(AH_COMPILED_FLAGS) $(AH_LIB_OPTFLAGS) -MD -MP -MF $@.d -c $< -o $@

$(AH_BUILD_DIR)/obj/%.cpp.o: $(AH_ROOT)/%.cpp $(AH_LIB_FLAGS_STAMP) $(AH_CONFIG_FILE)
	$(call AH_LIB_COMPILE,$(AH_LIB_CXX),$(AH_CXXFLAGS))

$(AH_BUILD_DIR)/obj/%.mm.o: $(AH_ROOT)/%.mm $(AH_LIB_FLAGS_STAMP) $(AH_CONFIG_FILE)
	$(call AH_LIB_COMPILE,$(AH_LIB_CXX),$(AH_CXXFLAGS) -x objective-c++)

$(AH_BUILD_DIR)/obj/%.c.o: $(AH_ROOT)/%.c $(AH_LIB_FLAGS_STAMP) $(AH_CONFIG_FILE)
	$(call AH_LIB_COMPILE,$(AH_LIB_CC),$(AH_CFLAGS))

# Game flags: this is the game's side of the fingerprint.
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

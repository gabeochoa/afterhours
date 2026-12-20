# Debug level as a named profile, with the trade stated.
#
#   AH_DEBUG_DEFAULT := line    # optional, before the include
#   include tools/debug.mk      # AH_DEBUG=full|modules|line|none
#
# Apple clang defaults to standalone debug info, so every translation unit
# re-emits every type it can see. In the audit that was about 10.8 MB of
# DWARF in a 17.4 MB hello object, -gline-tables-only saved 0.45s and -g0
# 1.11s, and one downstream makefile had already written down that full -g
# "emits ~3x the DWARF per TU and dominated compile time" while still
# defaulting to it. Nobody was wrong; there was just no name for the choice.
#
#   modules  -gmodules           types once, in the PCH, referenced by the
#                                objects that include it. Not the default,
#                                because measured against a PCH it saved no
#                                CPU worth naming and 2 to 6 percent of the
#                                object: what a screen instantiates itself is
#                                most of its DWARF. The PCH also has to still
#                                be there when the debugger asks about a
#                                library type. A file without a PCH compiles
#                                as full either way.
#   line     -gline-tables-only  backtraces, profiling and sanitizer reports,
#                                no locals and no types. For examples run as
#                                tests and anything nobody steps through.
#   none     -g0                 CI, where nobody attaches a debugger. Taken
#                                from the CI environment variable rather than
#                                a workflow file, so every runner gets it.
#   full     -g                  every type in every object, standalone.
#
# Object directories carry the profile name, because make does not track
# flags and switching levels otherwise links whatever was built last.
#
# Full per file is not just -g at the end of the command line. Measured: a
# file compiled with -gmodules -g against a modules PCH still carries a
# DW_TAG_module and no library types of its own, so the makefiles compile a
# full-debug file without a PCH as well. One file pays the parse and is
# honest about it.

AH_DEBUG_DEFAULT ?= full
AH_DEBUG ?= $(if $(CI),none,$(AH_DEBUG_DEFAULT))

ifeq ($(AH_DEBUG),full)
AH_DEBUG_FLAGS := -g
else ifeq ($(AH_DEBUG),modules)
AH_DEBUG_FLAGS := -gmodules
else ifeq ($(AH_DEBUG),line)
AH_DEBUG_FLAGS := -gline-tables-only
else ifeq ($(AH_DEBUG),none)
AH_DEBUG_FLAGS := -g0
else
$(error AH_DEBUG is "$(AH_DEBUG)"; use full, modules, line or none)
endif

# C has no PCH to put types in.
AH_C_DEBUG_FLAGS := $(if $(filter modules,$(AH_DEBUG)),-g,$(AH_DEBUG_FLAGS))

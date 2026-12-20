# ccache, configured so it can cache this tree at all.
#
#   include tools/cache.mk       # AH_CACHE=ccache turns it on
#
# Gives AH_CACHE_PREFIX (ccache or nothing) and exports
# the settings. One file because the settings are the whole job and four
# makefiles guessing them is how downstream ended up with ccache switched
# on and caching no PCH translation unit: measured with ccache 4.8, two
# calls, both "Could not use precompiled header", because
# sloppiness=pch_defines,time_macros was missing. The PCH half of that
# contract is -Xclang -fno-pch-timestamp in tools/ah_pch.py.
#
# include_file_mtime,ctime is ccache's newly-created-header race. It is safe
# here for the reason its manual gives: prerequisites are explicit and the
# PCH is renamed into place, so nobody is modifying a header mid-compile.
#
# What shares, measured rather than hoped. A rebuilt PCH in the same
# checkout is byte-identical, so branch switches, repeat clean builds and
# CI, whose workspace path is stable, hit. Across clones nothing here
# shares, for two separate reasons. A PCH translation unit cannot: clang
# stores absolute header paths in the PCH whatever prefix maps say, so two
# clones' PCHs differ and ccache hashes the PCH. Plain objects could, with
# CCACHE_BASEDIR and a debug prefix map, and that is how this file first
# shipped and what CI caught: base_dir does not only change the hash, it
# rewrites the include paths it recognises to be relative to the compile
# directory before running the compiler. The bundled Roboto is found from
# __FILE__ in src/backends/raylib/font_helper.h, so a test compiled in
# tests/ baked in ../output/.afh-include/... and then ran from the repo root
# and found no font. The debug prefix map was innocent; it only touches
# DWARF. Sharing the small plain objects across clones is not worth a
# special-case font path in every makefile, or the next __FILE__ asset
# breaking the same way.
#
# 50 GB by default because 5 GB is a few configurations of 10 MB objects
# evicting each other. CI sets its own, smaller. Nothing here caches the
# PCHs themselves: a restored PCH is older than the checkout that just
# happened, so it would be rebuilt anyway.

AH_CACHE ?= none
AH_CACHE_PREFIX :=

ifeq ($(AH_CACHE),ccache)
AH_CACHE_PREFIX := ccache
CCACHE_SLOPPINESS ?= pch_defines,time_macros,include_file_mtime,include_file_ctime
CCACHE_MAXSIZE ?= 50G
export CCACHE_SLOPPINESS CCACHE_MAXSIZE
else ifneq ($(AH_CACHE),none)
$(error AH_CACHE is "$(AH_CACHE)"; use none or ccache)
endif

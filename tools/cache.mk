# ccache, configured so it can cache this tree at all.
#
#   AH_CACHE_ROOT := $(ROOT)     # before the include
#   include tools/cache.mk       # AH_CACHE=ccache turns it on
#
# Gives AH_CACHE_PREFIX (ccache or nothing) and AH_CACHE_FLAGS, and exports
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
# CI, whose workspace path is stable, hit. Across clones a PCH translation
# unit does not: clang stores absolute header paths in the PCH whatever
# prefix maps say, so two clones' PCHs differ and ccache hashes the PCH.
# Plain objects do share across clones, and only with both CCACHE_BASEDIR
# and a debug prefix map, because otherwise ccache puts the working
# directory in the hash to protect debug info. The map is to the repo root,
# so a debugger started there finds the sources.
#
# 50 GB by default because 5 GB is a few configurations of 10 MB objects
# evicting each other. CI sets its own, smaller. Nothing here caches the
# PCHs themselves: a restored PCH is older than the checkout that just
# happened, so it would be rebuilt anyway.

AH_CACHE ?= none
AH_CACHE_PREFIX :=
AH_CACHE_FLAGS :=

ifeq ($(AH_CACHE),ccache)
AH_CACHE_PREFIX := ccache
CCACHE_SLOPPINESS ?= pch_defines,time_macros,include_file_mtime,include_file_ctime
CCACHE_BASEDIR ?= $(HOME)
CCACHE_MAXSIZE ?= 50G
export CCACHE_SLOPPINESS CCACHE_BASEDIR CCACHE_MAXSIZE
ifneq ($(strip $(AH_CACHE_ROOT)),)
AH_CACHE_FLAGS := -fdebug-prefix-map=$(AH_CACHE_ROOT)=.
endif
else ifneq ($(AH_CACHE),none)
$(error AH_CACHE is "$(AH_CACHE)"; use none or ccache)
endif

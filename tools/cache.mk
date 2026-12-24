# ccache for PCH TUs; no BASEDIR (it rewrites __FILE__ asset paths).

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
AH_CXX := $(AH_CACHE_PREFIX) $(CXX)
AH_CC := $(AH_CACHE_PREFIX) $(CC)

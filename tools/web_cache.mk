# Web ccache, shared by web.mk and the sokol example. Sibling #596 owns the
# native cache.mk; fold these together when both land.

WEB_CACHE ?= none
ifneq ($(filter-out none ccache,$(WEB_CACHE)),)
$(error WEB_CACHE is "$(WEB_CACHE)"; use none or ccache)
endif

# ccache wraps em++'s clang. No BASEDIR: rewrites __FILE__ paths (#596).
ifeq ($(WEB_CACHE),ccache)
export EM_COMPILER_WRAPPER := ccache
CCACHE_SLOPPINESS ?= pch_defines,time_macros,include_file_mtime,include_file_ctime
CCACHE_MAXSIZE ?= 50G
export CCACHE_SLOPPINESS CCACHE_MAXSIZE
endif

# No libraylib: the example doubles its input and stubs the rest, like the tests.
RAYLIB_PREFIX := $(shell brew --prefix raylib 2>/dev/null)
BREW_PREFIX   := $(shell brew --prefix 2>/dev/null)

EXTRA_FLAGS = -DAFTER_HOURS_USE_RAYLIB \
              -isystem $(BREW_PREFIX)/include -isystem $(RAYLIB_PREFIX)/include
LDFLAGS     = $(RAYLIB_FRAMEWORKS)

include ../../common.mk

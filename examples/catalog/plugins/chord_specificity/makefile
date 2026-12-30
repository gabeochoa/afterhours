RAYLIB_PREFIX := $(shell brew --prefix raylib 2>/dev/null)
BREW_PREFIX   := $(shell brew --prefix 2>/dev/null)

EXTRA_FLAGS = -DAFTER_HOURS_USE_RAYLIB -DAFTER_HOURS_ENABLE_E2E_TESTING \
              -isystem $(BREW_PREFIX)/include -isystem $(RAYLIB_PREFIX)/include
LDFLAGS     = -L$(RAYLIB_PREFIX)/lib -lraylib $(RAYLIB_FRAMEWORKS)

include ../../common.mk

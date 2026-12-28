# Brew prefixes and the <afterhours/...> pin, once for every makefile.

BREW_PREFIX ?= $(shell brew --prefix 2>/dev/null)
ifeq ($(strip $(BREW_PREFIX)),)
BREW_PREFIX := /opt/homebrew
endif

RAYLIB_PREFIX ?= $(shell brew --prefix raylib 2>/dev/null)
ifeq ($(strip $(RAYLIB_PREFIX)),)
RAYLIB_PREFIX := $(BREW_PREFIX)/Cellar/raylib/5.5
endif

# $(call ah_pin_include,INCLUDE_ROOT,CHECKOUT): a bare -isystem on the parent
# silently picks up a sibling clone when the checkout has another name.
ah_pin_include = $(shell mkdir -p $(1) && ln -sfn $(2) $(1)/afterhours)

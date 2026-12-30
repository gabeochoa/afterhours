# Absolute, so the binary finds the models whatever directory it runs from.
EXTRA_FLAGS = -DMODELS_DIR='"$(abspath ..)"'
RAYLIB = 1

NO_DEFAULT_TEST = 1

include ../../common.mk

.PHONY: test
test: $(EXE)
	$(EXE) --test-frames=3

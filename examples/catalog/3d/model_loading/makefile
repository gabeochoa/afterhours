# Absolute, so the binary finds the model whatever directory it runs from.
EXTRA_FLAGS = -DMODEL_PATH='"$(abspath ../tree-large.glb)"'
RAYLIB = 1

NO_DEFAULT_TEST = 1

include ../../common.mk

.PHONY: test
test: $(EXE)
	$(EXE) --test-frames=3

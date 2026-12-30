# -O2: a stress test built at -O0 measures the debug build.
# Absolute, so the binary finds the model whatever directory it runs from.
EXTRA_FLAGS = -O2 -DMODEL_PATH='"$(abspath ../tree-large.glb)"'
RAYLIB = 1

NO_DEFAULT_TEST = 1

include ../../common.mk

.PHONY: test
test: $(EXE)
	$(EXE) --count=8 --test-frames=3

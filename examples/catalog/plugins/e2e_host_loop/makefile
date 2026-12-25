SRCS        = main.cpp ../../../web/sokol_impl.cc
EXTRA_FLAGS = -DAFTER_HOURS_USE_SOKOL -x objective-c++ \
              -DAFTERHOURS_EXAMPLE_FONT='"$(abspath ../../../../src/assets/fonts/Roboto-Regular.ttf)"'
LDFLAGS     = -framework Metal -framework MetalKit -framework Cocoa \
              -framework QuartzCore -framework AudioToolbox -framework Foundation

include ../../common.mk

.DEFAULT_GOAL := e2e
.PHONY: e2e
e2e: $(EXE)
	@rm -f $(OUT)/counter.png
	@$(EXE) --headless --test-script counter.e2e --screenshot-dir $(OUT)
	@test -s $(OUT)/counter.png || { echo "screenshot counter wrote no PNG"; exit 1; }

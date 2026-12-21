SRCS        = main.cpp ../../../web/sokol_impl.cc
EXTRA_FLAGS = -DAFTER_HOURS_USE_SOKOL -x objective-c++ \
              -DAFTERHOURS_EXAMPLE_FONT='"$(abspath ../../../../src/assets/fonts/Roboto-Regular.ttf)"'
LDFLAGS     = -framework Metal -framework MetalKit -framework Cocoa \
              -framework QuartzCore -framework AudioToolbox -framework Foundation

include ../../common.mk

# Sokol because it's the RunConfig backend that renders without a window, so
# CI runs the same binary a person opens. The screenshot goes to output/
# rather than here, and the test insists it exists, since a screenshot
# command with no source queues its name and quietly writes nothing.
.DEFAULT_GOAL := e2e
.PHONY: e2e
e2e: $(EXE)
	@rm -f $(OUT)/counter.png
	@$(EXE) --headless --test-script counter.e2e --screenshot-dir $(OUT)
	@test -s $(OUT)/counter.png || { echo "screenshot counter wrote no PNG"; exit 1; }

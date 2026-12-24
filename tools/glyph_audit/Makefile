# glyph_audit: which characters a game's text uses that its fonts can't draw.
CXX := clang++
ROOT := $(realpath ../..)
OUT  := $(ROOT)/output
INCLUDE_ROOT := $(CURDIR)/.afh-include
$(shell mkdir -p $(INCLUDE_ROOT) && ln -sfn $(ROOT) $(INCLUDE_ROOT)/afterhours)
all: $(OUT)/glyph_audit
$(OUT)/glyph_audit: glyph_audit.cpp $(ROOT)/src/glyph_audit.h $(ROOT)/src/font_coverage.h
	$(CXX) -std=c++20 -Wall -Wextra -O2 -isystem $(INCLUDE_ROOT) $< -o $@
clean:
	rm -rf $(OUT)/glyph_audit $(INCLUDE_ROOT)
.PHONY: all clean

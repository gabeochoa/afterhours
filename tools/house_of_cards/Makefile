# house_of_cards: bake impostor cards from a model, and score them against it.
#
#   make           build bake and compare into output/
#   make check     bake every example model and compare; strips, heatmaps and
#                  bakes land in output/house_of_cards/

include ../common.mk
CARDS := $(OUT)/house_of_cards

.PHONY: all check clean

all: $(OUT)/hoc_bake $(OUT)/hoc_compare

$(OUT)/hoc_bake: bake.cpp
	$(CXX) $(FLAGS) -MF $@.d $< $(LDFLAGS) -o $@

$(OUT)/hoc_compare: compare.cpp
	$(CXX) $(FLAGS) -MF $@.d $< $(LDFLAGS) -o $@

check: all
	@mkdir -p $(CARDS)
	@for m in $(MODELS); do \
	  n=$$(basename $${m%.*}); \
	  $(OUT)/hoc_bake $$m $(CARDS)/$$n >/dev/null && \
	  $(OUT)/hoc_compare $$m $(CARDS)/$$n --strip $(CARDS)/$${n}_strip.png \
	    --diff $(CARDS)/$${n}_diff.png | tail -n +2 || exit 1; \
	done

clean:
	rm -rf $(OUT)/hoc_bake $(OUT)/hoc_compare $(OUT)/hoc_*.d $(OUT)/hoc_*.dSYM $(CARDS) $(INCLUDE_ROOT)

-include $(OUT)/hoc_bake.d $(OUT)/hoc_compare.d

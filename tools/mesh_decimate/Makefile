
include ../common.mk
LOW := $(OUT)/mesh_decimate

.PHONY: all check clean

all: $(OUT)/decimate

$(OUT)/decimate: decimate.cpp mesh_decimate.h
	$(CXX) $(FLAGS) -MF $@.d $< $(LDFLAGS) -o $@

check: all
	@mkdir -p $(LOW)
	@for m in $(MODELS); do \
	  n=$$(basename $${m%.*}); \
	  $(OUT)/decimate $$m $(LOW)/$${n}_low --cell-fraction 0.12 || exit 1; \
	  $(OUT)/decimate $$m $(LOW)/$${n}_heavy --cell-fraction 0.35 || exit 1; \
	done

clean:
	rm -rf $(OUT)/decimate $(OUT)/decimate.d $(OUT)/decimate.dSYM $(LOW) $(INCLUDE_ROOT)

-include $(OUT)/decimate.d

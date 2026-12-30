// Widgets on the same layer paint in the order they were built. MinGW used to
// take its own sort behind this macro, which moved them around, so set it here
// to check that every platform now takes the same path.
#define __WIN32 1

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using Action = ui_test::TestInputAction;

template <typename Renderer> static void paints_in_order() {
  ui_test::ImmTestHarness h;
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, Font{});
  fonts.load_font(UIComponent::UNSET_FONT, Font{});
  h.begin_frame();
  const auto box = [&](int i, int layer, unsigned char red) {
    div(h.context(), mk(h.root(), i),
        ComponentConfig{}
            .with_size({pixels(50), pixels(50)})
            .with_absolute_position(10, 10)
            .with_custom_background(Color{red, 0, 0, 255})
            .with_render_layer(layer));
  };
  box(0, 2, 101);
  box(1, 2, 102);
  box(2, 2, 103);
  box(3, 1, 104);
  h.layout_only();

  capture::enable();
  capture::clear();
  Renderer{}.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  std::vector<int> reds;
  for (const auto &call : capture::calls())
    if (call.color.r > 100 && call.color.r < 105 && call.color.g == 0)
      reds.push_back(call.color.r);
  CHECK((reds == std::vector<int>{104, 101, 102, 103}));
}

TEST(immediate_keeps_build_order) { paints_in_order<RenderImm<Action>>(); }
TEST(batched_keeps_build_order) { paints_in_order<RenderBatched<Action>>(); }

int main() { return ui_test::run_registered_tests("paint order"); }

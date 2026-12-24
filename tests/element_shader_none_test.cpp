// An element shader on the none backend: no program to upload to, so the
// uploads say false and the widget draws its ordinary colours. What this
// guards is the failure mode -- a crash, a dropped widget, or a log line
// per element per frame would all be worse than plain colours in a test
// harness that never had a GPU.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

TEST(element_shader_is_a_no_op_without_a_gpu) {
  graphics::ShaderType fake;
  fake.id = 7; // a handle from nowhere; nothing may dereference it
  struct Block { float a[4]; };
  ElementShader effect(fake);
  effect.with_uniform_block(Block{{1, 0, 0, 1}})
      .with_progress(0.5f)
      .with_clip(ShaderClip::inset_fraction(0.f, 0.f, 0.25f, 0.f));
  CHECK(!effect.apply());
  CHECK(!apply_shader_uniforms(fake, effect.uniforms.data(),
                               effect.uniforms.size()));
  CHECK(!set_shader_float(fake, "u_progress", 0.5f));

  for (int renderer = 0; renderer < 2; renderer++) {
    ui_test::ImmTestHarness h;
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(120), pixels(60)})
            .with_absolute_position(20, 20)
            .with_corner_radius(0)
            .with_custom_background(Color{200, 60, 40, 255})
            .with_element_shader(effect));
    const auto &calls = renderer ? h.render_batched() : h.render();
    bool painted = false;
    for (const auto &c : calls)
      if (c.color.r == 200 && c.color.g == 60) painted = true;
    CHECK(painted); // the widget is still there, in its own colour
  }
}

int main() { return ui_test::run_registered_tests("element shader (none)"); }

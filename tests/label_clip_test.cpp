// label_clip_test.cpp
// A label is scissored to its own box ("Clip: text is clipped at
// container boundary" is the documented default). Before this, nothing
// clipped a label to its own rect, so an over-long label -- the doubled
// string of a pseudo-locale stress, say -- drew straight over its
// neighbours. These tests inspect the batched renderer's command
// buffer: the label's text must sit between a scissor of its own box
// and a restore of whatever clip surrounded it.

#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/debug_overlay.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

static ComponentConfig positioned(float x, float y, float w, float height) {
  return ComponentConfig{}.with_size({pixels(w), pixels(height)})
      .with_absolute_position(x, y).with_corner_radius(0)
      .with_skip_grid_snap(true).with_transparent_bg();
}

static std::vector<RenderPrimitive> collect(ImmTestHarness &h, Entity &ent) {
  auto &fonts = *h.render_font();
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  RenderBatched<TestInputAction> renderer;
  renderer.collect(buffer, h.context(), fonts, ent, 1000);
  const auto &cmds = buffer.commands();
  return std::vector<RenderPrimitive>(cmds.begin(), cmds.end());
}

static bool is_scissor(const RenderPrimitive &c, int x, int y, int w, int h) {
  return c.type == RenderPrimitiveType::ScissorStart &&
         c.data.scissor.x == x && c.data.scissor.y == y &&
         c.data.scissor.width == w && c.data.scissor.height == h;
}

TEST(label_text_is_scissored_to_its_own_box) {
  ImmTestHarness h;
  auto box = div(h.context(), mk(h.root(), 0),
                 positioned(10, 10, 100, 30)
                     .with_label("a label far too long for this box")
                     .with_font(UIComponent::DEFAULT_FONT, pixels(16)));
  h.layout_only();
  const auto cmds = collect(h, box.ent());
  int scissor_at = -1, text_at = -1, end_at = -1;
  for (int i = 0; i < static_cast<int>(cmds.size()); i++) {
    if (cmds[i].entity_id != box.id())
      continue;
    if (scissor_at < 0 && is_scissor(cmds[i], 10, 10, 100, 30))
      scissor_at = i;
    if (cmds[i].type == RenderPrimitiveType::Text && text_at < 0)
      text_at = i;
    if (text_at >= 0 && cmds[i].type == RenderPrimitiveType::ScissorEnd)
      end_at = i;
  }
  CHECK(scissor_at >= 0);
  CHECK(text_at > scissor_at);
  CHECK(end_at > text_at);
}

TEST(label_clip_restores_the_ancestor_clip) {
  ImmTestHarness h;
  auto parent = div(h.context(), mk(h.root(), 0),
                    positioned(0, 0, 200, 100).with_overflow(Overflow::Hidden));
  auto box = div(h.context(), mk(parent.ent(), 0),
                 positioned(10, 10, 100, 30)
                     .with_label("a label far too long for this box")
                     .with_font(UIComponent::DEFAULT_FONT, pixels(16)));
  h.layout_only();
  const auto cmds = collect(h, box.ent());
  int own_at = -1, text_at = -1, restore_at = -1, end_at = -1;
  for (int i = 0; i < static_cast<int>(cmds.size()); i++) {
    if (cmds[i].entity_id != box.id())
      continue;
    if (own_at < 0 && is_scissor(cmds[i], 10, 10, 100, 30))
      own_at = i;
    if (cmds[i].type == RenderPrimitiveType::Text && text_at < 0)
      text_at = i;
    if (text_at >= 0 && restore_at < 0 && is_scissor(cmds[i], 0, 0, 200, 100))
      restore_at = i;
    if (restore_at >= 0 && cmds[i].type == RenderPrimitiveType::ScissorEnd)
      end_at = i;
  }
  CHECK(own_at >= 0);
  CHECK(text_at > own_at);
  CHECK(restore_at > text_at);
  CHECK(end_at > restore_at);
}

TEST(wrapped_lines_that_do_not_fit_are_dropped_not_sliced) {
  ImmTestHarness h;
  auto box = div(h.context(), mk(h.root(), 0),
                 positioned(10, 10, 220, 28)
                     .with_label("Friend requests Friend requests")
                     .with_font(UIComponent::DEFAULT_FONT, pixels(18))
                     .with_text_overflow(TextOverflow::Wrap));
  h.layout_only();
  const auto cmds = collect(h, box.ent());
  int texts = 0;
  for (const auto &c : cmds) {
    if (c.entity_id != box.id() || c.type != RenderPrimitiveType::Text)
      continue;
    texts++;
    const auto &r = c.data.text.rect;
    CHECK(r.y >= 10.f - 0.5f);
    CHECK(r.y + r.height <= 10.f + 28.f + 0.5f);
  }
  CHECK(texts >= 1);
}

TEST(immediate_renderer_queues_blur_like_batched) {
  ImmTestHarness h;
  h.begin_frame();
  div(h.context(), mk(h.root(), 0), positioned(10,10,100,30)
      .with_custom_background(Color{20,20,20,255}).with_blur(6.f));
  blur_requests().clear();
  h.render();
  CHECK(blur_requests().size()==1);
  if (blur_requests().size()==1) {
    CHECK(blur_requests()[0].radius==6.f);
    CHECK(blur_requests()[0].rect.x==10.f && blur_requests()[0].rect.width==100.f);
  }
  blur_requests().clear();
}

TEST(access_underline_uses_measured_line_height) {
  ImmTestHarness h;
  // Sokol's line height is not the font size; the batched path underlines
  // at the measured bottom, so the immediate one must too.
  set_measure_text_fn([](const char *text, float font_size, float){
    return Vector2Type{static_cast<float>(std::string_view(text?text:"").size())*font_size*0.5f,
                       font_size*1.5f};});
  clear_draw_calls();
  draw_text_in_rect(*h.render_font(), "File", {10,10,100,40}, TextAlignment::Left,
      Color{255,255,255,255}, false, std::nullopt, std::nullopt, 0.f,0.f,0.f,
      TextOverflow::Clip, 0.f, 16.f, true, Vector2Type{0.f,0.f}, false, 0.f,
      TextEffects{}, VerticalAlignment::Middle, 0, 1);
  bool found=false;
  for (const auto &c: draw_calls())
    if (c.op=="rectangle" && c.rect.height==1.f) { found=true; CHECK(c.rect.y==41.f); }
  CHECK(found);
}

TEST(batched_blend_end_restores_the_callers_mode) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  blend::Mode observed = blend::Mode::Alpha;
  RenderPrimitive::CustomDrawFn probe = [&](RectangleType){ observed = blend::current(); };
  buffer.add_blend_start(blend::Mode::Multiplied, 0);
  buffer.add_rectangle({0,0,4,4}, Color{255,255,255,255}, 0);
  buffer.add_blend_end(0);
  buffer.add_custom({}, &probe, 0);
  set_blend_mode(blend::Mode::Additive);
  BatchedRenderer renderer; FontManager fonts;
  renderer.render(buffer, fonts);
  CHECK(observed == blend::Mode::Additive);
  CHECK(blend::current() == blend::Mode::Additive);

  // An unbalanced start, and a caller on separate factors.
  const blend::Separate separate = blend::Separate::multiply_preserving_alpha();
  RenderCommandBuffer open(arena);
  open.add_blend_start(blend::Mode::Multiplied, 0);
  open.add_rectangle({0,0,4,4}, Color{255,255,255,255}, 0);
  set_blend_mode_separate(separate);
  renderer.render(open, fonts);
  CHECK(blend::current() == blend::Mode::CustomSeparate);
  CHECK(blend::current_separate() == separate);
  set_blend_mode(blend::Mode::Alpha);
}

TEST(text_units_own_their_strings) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  std::string word = "before";
  std::vector<TextUnitInstance> units{{word.c_str(),0.f,0.f,20.f,Color{255,255,255,255}}};
  buffer.add_text_units({0,0,100,20}, units.data(), units.size(), "default", 0);
  word.assign("after!");
  CHECK(buffer.commands().size()==1);
  CHECK(std::string(buffer.commands()[0].data.text_units.units[0].text)=="before");
}

TEST(first_mouse_frame_has_no_delta) {
  MousePointerState mouse;
  mouse.update(0.016f, -1);
  CHECK(mouse.delta.x == 0.f && mouse.delta.y == 0.f);
}

TEST(debug_overlay_flags_top_left_overflow) {
    ImmTestHarness h;
    h.begin_frame();
    auto parent = div(h.context(), mk(h.root(), 0), ComponentConfig{}
        .with_size({pixels(100),pixels(80)}).with_absolute_position(50,50));
    auto child = div(h.context(), mk(parent.ent(), 0), ComponentConfig{}
        .with_size({pixels(20),pixels(20)}).with_absolute_position(60,60));
    h.layout_only();
    // A child can escape through the leading edges too (negative translate
    // in layout terms); move only its computed position, as layout would.
    child.ent().get<UIComponent>().computed_rel[Axis::X] = 30.f;
    child.ent().get<UIComponent>().computed_rel[Axis::Y] = 30.f;
    capture::enable(); capture::clear();
    LayoutDebugOverlay<ui_test::TestInputAction> overlay(ui_test::TestInputAction::None);
    overlay.for_each_with(parent.ent(), parent.ent().get<UIComponent>(), 0.f);
    bool red=false;
    for (const auto &c: capture::calls())
      if (c.op=="rectangle_outline" && c.color.r==255 && c.color.g==50) red=true;
    CHECK(red);
}
int main() { return ui_test::run_registered_tests("label clip"); }

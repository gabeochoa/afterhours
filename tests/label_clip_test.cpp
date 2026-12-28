// label_clip_test.cpp
// A label is scissored to its own box ("Clip: text is clipped at
// container boundary" is the documented default). Before this, nothing
// clipped a label to its own rect, so an over-long label -- the doubled
// string of a pseudo-locale stress, say -- drew straight over its
// neighbours. These tests inspect the batched renderer's command
// buffer: the label's text must sit between a scissor of its own box
// and a restore of whatever clip surrounded it.

#include "ui_test_harness.h"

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

// A line that partly fits is clipped, not dropped. This test used to assert
// the opposite -- every drawn line wholly inside the box -- which is how a
// label sized tighter than its face came to draw its bubble and none of its
// text: the scissor installed by the same change would have shown the line
// with a pixel or two shaved, and the drop showed nothing and said nothing.
TEST(wrapped_lines_that_partly_fit_are_clipped_not_dropped) {
  ImmTestHarness h;
  auto box = div(h.context(), mk(h.root(), 0),
                 positioned(10, 10, 220, 28)
                     .with_label("Friend requests Friend requests")
                     .with_font(UIComponent::DEFAULT_FONT, pixels(18))
                     .with_text_overflow(TextOverflow::Wrap));
  h.layout_only();
  const auto cmds = collect(h, box.ent());
  std::vector<RectangleType> texts;
  int scissor_at = -1, last_text_at = -1;
  for (int i = 0; i < static_cast<int>(cmds.size()); i++) {
    if (cmds[i].entity_id != box.id())
      continue;
    if (scissor_at < 0 && is_scissor(cmds[i], 10, 10, 220, 28))
      scissor_at = i;
    if (cmds[i].type == RenderPrimitiveType::Text) {
      texts.push_back(cmds[i].data.text.rect);
      last_text_at = i;
    }
  }
  // Two 18px lines in a 28px box: the second starts inside it and ends past
  // it, so it draws, under the scissor that clips it.
  CHECK(texts.size() == 2);
  if (texts.size() != 2)
    return;
  CHECK_APPROX(texts[0].y, 10.f);
  CHECK_APPROX(texts[1].y, 28.f);
  CHECK(texts[1].y + texts[1].height > 10.f + 28.f);
  CHECK(scissor_at >= 0 && scissor_at < last_text_at);
}

namespace {

struct Painted {
  std::vector<std::string> lines;
  bool truncated = false;
};

// One label, either renderer, at the arithmetic the harness measures with:
// a line is as tall as its font size.
Painted paint(bool batched, ComponentConfig config) {
  ImmTestHarness h;
  auto box = div(h.context(), mk(h.root(), 0), config);
  if (batched)
    h.render_batched();
  else
    h.render();
  Painted out;
  for (const auto &c : h.drawn("text"))
    out.lines.push_back(c.text);
  out.truncated = box.ent().get<HasLabel>().truncated;
  return out;
}

} // namespace

// The gap's own geometry. A paragraph sized to its own pitch with a 5px text
// inset leaves a 6px box for one 13px line and 22px for two, and every
// styled label takes the runs loop whether it has one line or many.
TEST(a_styled_line_taller_than_its_box_still_draws_in_both_renderers) {
  for (const bool batched : {false, true}) {
    const Painted one = paint(
        batched, positioned(10, 10, 220, 6)
                     .with_styled_label({TextSpan{"the only line",
                                                  Color{255, 255, 255, 255}}})
                     .with_font(UIComponent::DEFAULT_FONT, pixels(13)));
    CHECK(one.lines.size() == 1);
    CHECK(!one.lines.empty() && one.lines[0] == "the only line");
    CHECK(one.truncated);

    const Painted two = paint(
        batched,
        positioned(10, 10, 220, 22)
            .with_styled_label(
                {TextSpan{"first\n", Color{255, 255, 255, 255}},
                 TextSpan{"second", Color{200, 200, 200, 255}}})
            .with_font(UIComponent::DEFAULT_FONT, pixels(13)));
    CHECK(two.lines.size() == 2);
    CHECK(two.lines.size() == 2 && two.lines[1] == "second");
  }
}

// Only a top past the box has nothing to show, and that line is still not
// paid for. A box exactly one line tall is the edge: the next line starts
// where the box ends.
TEST(a_line_whose_top_is_past_the_box_is_the_one_dropped) {
  for (const bool batched : {false, true}) {
    const Painted painted = paint(
        batched, positioned(10, 10, 220, 28)
                     .with_label("one\ntwo\nthree\nfour")
                     .with_font(UIComponent::DEFAULT_FONT, pixels(18)));
    CHECK(painted.lines.size() == 2);
    CHECK(painted.lines.size() == 2 && painted.lines[0] == "one" &&
          painted.lines[1] == "two");
    CHECK(painted.truncated);

    const Painted exact = paint(
        batched, positioned(10, 10, 220, 18)
                     .with_label("one\ntwo")
                     .with_font(UIComponent::DEFAULT_FONT, pixels(18)));
    CHECK(exact.lines.size() == 1);

    // And a block that fits is untouched, truncation included.
    const Painted fits = paint(
        batched, positioned(10, 10, 220, 36)
                     .with_label("one\ntwo")
                     .with_font(UIComponent::DEFAULT_FONT, pixels(18)));
    CHECK(fits.lines.size() == 2);
    CHECK(!fits.truncated);
  }
}

// A caller who pinned the pitch has said what a line is. A row tighter than
// the face draws every row that starts in the box, rather than failing a fit
// check against a height it never asked for.
TEST(a_pinned_pitch_tighter_than_the_face_draws_its_rows) {
  for (const bool batched : {false, true}) {
    const Painted painted = paint(
        batched, positioned(10, 10, 220, 20)
                     .with_styled_label(
                         {TextSpan{"one\ntwo\nthree",
                                   Color{255, 255, 255, 255}}})
                     .with_font(UIComponent::DEFAULT_FONT, pixels(18))
                     .with_line_height(pixels(12)));
    CHECK(painted.lines.size() == 2);
  }
}

int main() { return ui_test::run_registered_tests("label clip"); }

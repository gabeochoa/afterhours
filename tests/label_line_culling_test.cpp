// A label that touches its clip drew every line it held. Both renderers
// computed the ancestor clip and used it only as a scissor, then handed the
// label's own rect to the text loops, which skip a line only past the
// label's own box -- which for a label sized to its content never happens.
// Scrolling a split through a 1,500-line turn put a few thousand lines into
// a window showing a few dozen; the scissor hid them, so the picture looked
// right until the vertices ran out and the rest of the frame vanished.
//
// The assertions are draw counts and which lines, because the pixels are
// supposed to be the ones the scissor already produced.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

std::string lines(int count) {
  std::string out;
  for (int i = 0; i < count; i++) {
    if (i)
      out += '\n';
    out += "line " + std::to_string(i);
  }
  return out;
}

ComponentConfig positioned(float x, float y, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_corner_radius(0)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_text_inset(0.f, 0.f);
}

struct Painted {
  std::vector<std::string> texts;
  std::vector<RectangleType> bands;
  bool truncated = false;
};

// A 100px clip at y=200, and a label of 20px lines starting 170px above it.
// Line 8 is cut by the top edge and line 13 by the bottom one, so six lines
// can show however many the label holds.
Painted paint(bool batched, int count, bool styled = false,
              bool selectable = false, bool clipped = true,
              float rotation = 0.f, bool rich = false) {
  ImmTestHarness h;
  auto parent = div(h.context(), mk(h.root(), 0),
                    clipped ? positioned(0, 200, 320, 100)
                                  .with_overflow(Overflow::Hidden)
                            : positioned(0, 200, 320, 100));
  ComponentConfig config =
      positioned(0, -170, 320, static_cast<float>(count * 20))
          .with_font(UIComponent::DEFAULT_FONT, pixels(20));
  if (rich) {
    std::string text;
    for (int i = 0; i < count; i++)
      text += (i ? "\n" : "") + std::string("line ") + std::to_string(i) +
              " [icon:coin]";
    config.with_rich_label(text);
  } else if (styled)
    config.with_styled_label({TextSpan{lines(count), Color{255, 255, 255, 255}}});
  else
    config.with_label(lines(count));
  if (selectable)
    config.with_selectable_text();
  if (rotation != 0.f)
    config.with_rotation(rotation);
  auto box = div(h.context(), mk(parent.ent(), 0), config);
  if (selectable)
    h.context().set_text_selection(box.ent().id, 0, lines(count).size());
  if (batched)
    h.render_batched();
  else
    h.render();
  Painted out;
  for (const auto &c : h.drawn("text"))
    out.texts.push_back(c.text);
  for (const auto &c : draw_calls())
    if (c.color.r == 70 && c.color.g == 130 && c.color.b == 220) {
      out.bands.push_back(c.rect);
    }
  out.truncated = box.ent().get<HasLabel>().truncated;
  std::fprintf(stderr, "        batched=%d texts=%zu bands=%zu first=%s last=%s\n",
               batched, out.texts.size(), out.bands.size(),
               out.texts.empty() ? "-" : out.texts.front().c_str(),
               out.texts.empty() ? "-" : out.texts.back().c_str());
  return out;
}

} // namespace

TEST(a_tall_label_draws_the_lines_its_clip_shows) {
  for (const bool batched : {false, true}) {
    const Painted painted = paint(batched, 30);
    CHECK(painted.texts.size() == 6);
    CHECK(painted.texts.size() == 6 && painted.texts.front() == "line 8");
    CHECK(painted.texts.size() == 6 && painted.texts.back() == "line 13");
    // Scrolled out is not truncated: the label holds its lines perfectly
    // well, and a caller asking is asking about the box.
    CHECK(!painted.truncated);
  }
}

// The cost follows the viewport rather than the message, which is the whole
// claim: fifty times the lines, the same draws.
TEST(a_taller_message_costs_the_same_frame) {
  for (const bool batched : {false, true}) {
    CHECK(paint(batched, 30).texts == paint(batched, 1500).texts);
  }
}

TEST(styled_runs_are_culled_with_the_line_that_carries_them) {
  for (const bool batched : {false, true}) {
    const Painted painted = paint(batched, 30, true);
    CHECK(painted.texts.size() == 6);
    CHECK(painted.texts.size() == 6 && painted.texts.front() == "line 8");
  }
}

// Or a culled label would still paint its whole highlight.
TEST(selection_bands_are_on_the_same_span) {
  for (const bool batched : {false, true}) {
    const Painted painted = paint(batched, 30, false, true);
    CHECK(painted.texts.size() == 6);
    CHECK(painted.bands.size() == 6);
    for (const RectangleType &band : painted.bands)
      CHECK(band.y + band.height > 200.f && band.y < 300.f);
  }
}

// An inline object is on the line that carries it. Counting the texture
// provider is what shows it: a culled line must not ask for its coin.
TEST(inline_objects_are_culled_with_their_line) {
  static int asked = 0;
  register_inline_object(
      "icon:coin",
      InlineObjectEntry{1.f, "coin", {}, [] {
                          asked++;
                          return std::optional<InlineTexture>{};
                        }});
  for (const bool batched : {false, true}) {
    asked = 0;
    const Painted painted = paint(batched, 30, false, false, true, 0.f, true);
    CHECK(asked == 6);
    CHECK(painted.texts.size() == 6);
  }
}

TEST(no_clip_and_a_rotated_label_draw_everything) {
  for (const bool batched : {false, true}) {
    CHECK(paint(batched, 30, false, false, false).texts.size() == 30);
    // An axis-aligned clip says nothing about a turned label's lines, which
    // is why the scissor already exempts one.
    CHECK(paint(batched, 30, false, false, true, 30.f).texts.size() == 30);
  }
}

// The arithmetic on its own, at the edges a scene is clumsy at reaching.
TEST(the_span_at_its_edges) {
  using ui::detail::visible_line_span;
  const RectangleType rect{0, 0, 100, 1000};
  const RectangleType clip{0, 200, 100, 100};
  CHECK(visible_line_span(rect, 0, 20, 50, clip).first == 10);
  CHECK(visible_line_span(rect, 0, 20, 50, clip).last == 15);
  CHECK(visible_line_span(rect, 0, 20, 50, std::nullopt).last == 50);
  // Wholly above, wholly below, and a clip with nothing in it.
  const auto above = visible_line_span(rect, -1000, 20, 50, clip);
  CHECK(above.first == above.last);
  CHECK(visible_line_span(rect, 400, 20, 50, clip).first == 0);
  CHECK(visible_line_span(rect, 400, 20, 50, clip).last == 0);
  CHECK(visible_line_span(rect, 0, 20, 50, RectangleType{0, 200, 100, 0})
            .last == 0);
  // Sideways out of the clip is out of the clip.
  CHECK(visible_line_span(RectangleType{300, 0, 100, 1000}, 0, 20, 50, clip)
            .last == 0);
  // A shadow reaching in keeps its line: the row above the clip paints 8px
  // past itself, so it is still drawn the frame it crosses the edge.
  TextPaintExtent shadow;
  shadow.top = shadow.bottom = 8.f;
  CHECK(visible_line_span(rect, 0, 20, 50, clip, shadow).first == 9);
  CHECK(visible_line_span(rect, 0, 20, 50, clip, shadow).last == 16);
}

int main() { return ui_test::run_registered_tests("label line culling"); }

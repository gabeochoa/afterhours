// PreparedText: a layout a caller can keep.
//
// The interesting claims aren't coordinates. They're that a stored
// layout still describes what the renderers paint, that it survives the
// string and the widget it came from, and that a cache of them can't
// quietly serve last width's height. So the agreement case renders a
// real selectable label in both renderers and holds the prepared copy
// against the band the renderer painted, and the rest ask the questions
// a transcript asks before its row exists.

#include "ui_test_harness.h"

#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

const Color kInk{230, 230, 230, 255};
const Color kWarm{255, 180, 60, 255};

TextSpan span(const std::string &text, Color color = kInk) {
  return TextSpan{text, color, colors::FontWeight::Regular, std::nullopt};
}

void check_near(float got, float want, const char *what) {
  ui_test::check(std::fabs(got - want) < 0.01f, what, __FILE__, __LINE__);
  if (std::fabs(got - want) >= 0.01f)
    fprintf(stderr, "        got %.3f vs %.3f\n", got, want);
}
void check_rect(const RectangleType &got, const RectangleType &want) {
  check_near(got.x, want.x, "rect x");
  check_near(got.y, want.y, "rect y");
  check_near(got.width, want.width, "rect width");
  check_near(got.height, want.height, "rect height");
}

// The recording face charges half the font size a byte, so at 20px a
// character is 10px and the arithmetic below stays readable.
PreparedTextRequest request(float width = 180.f) {
  PreparedTextRequest r;
  r.width = width;
  r.font = UIComponent::DEFAULT_FONT;
  r.font_size = 20.f;
  r.inset = Vector2Type{10.f, 0.f};
  r.overflow = TextOverflow::Wrap;
  return r;
}

ComponentConfig message_box() {
  return ComponentConfig{}
      .with_size({pixels(180), pixels(90)})
      .with_absolute_position(20, 30)
      .with_styled_label({span("alpha "), span("beta gamma ", kWarm),
                          span("delta epsilon")})
      .with_font(UIComponent::DEFAULT_FONT, pixels(20))
      .with_alignment(TextAlignment::Left)
      .with_text_inset(10.f, 0.f)
      .with_text_overflow(TextOverflow::Wrap)
      .with_transparent_bg()
      .with_corner_radius(0.f)
      .with_skip_grid_snap(true);
}

} // namespace

TEST(height_comes_out_when_nobody_gave_one) {
  ImmTestHarness h;
  auto r = request();
  r.text = "alpha beta gamma delta epsilon";
  const PreparedText p = prepare_text(*h.render_font(), r);
  fprintf(stderr, "        %zu lines, box %.0fx%.0f, wants %.0fx%.0f\n",
          p.line_count(), p.box.width, p.box.height, p.laid_out_size().x,
          p.laid_out_size().y);
  CHECK(p.line_count() > 1);
  CHECK(p.lines.front().rect.y == 0.f);
  check_near(p.box.height, p.laid_out_height(), "box is the height it took");
  check_near(p.laid_out_height(), p.line_height * p.line_count(),
             "every line counted");
  for (const auto &line : p.lines)
    CHECK(line.drawn);

  // A narrower row is a taller row, which is the whole reason a list
  // can't keep one height a message.
  auto narrow = request(110.f);
  narrow.text = r.text;
  CHECK(prepare_text(*h.render_font(), narrow).laid_out_height() >
        p.laid_out_height());
}

TEST(laid_out_size_is_the_box_the_text_wants) {
  ImmTestHarness h;
  FontManager &fonts = *h.render_font();
  auto r = request(400.f);
  r.overflow = TextOverflow::Clip;
  r.text = "hi";
  const PreparedText p = prepare_text(fonts, r);
  // Two characters and both insets. A bubble sized to the bare line
  // would clip the text it was measured from.
  check_near(p.laid_out_size().x, 40.f, "hugs its text and its insets");
  CHECK(p.text_fits);

  r.text = "a line far too wide for the box it was given";
  r.width = 100.f;
  const PreparedText wide = prepare_text(fonts, r);
  CHECK(wide.laid_out_size().x > 100.f);
  CHECK(!wide.text_fits);
  CHECK(wide.truncated);

  // Nothing plausible for a question with no answer.
  auto broken = request(0.f);
  broken.text = "hi";
  CHECK(prepare_text(fonts, broken).empty());
  auto blank = request();
  CHECK(prepare_text(fonts, blank).empty());
  CHECK(prepare_text(fonts, blank).laid_out_height() == 0.f);
}

TEST(it_outlives_the_string_and_the_spans_it_came_from) {
  ImmTestHarness h;
  FontManager &fonts = *h.render_font();
  std::vector<PreparedText> rows;
  {
    std::string message = "alpha beta gamma";
    auto r = request();
    r.spans = {span(message.substr(0, 6)),
               span(message.substr(6), kWarm)};
    rows.push_back(prepare_text(fonts, r));
    message.assign(64, 'x');
    r.spans.clear();
  }
  rows.push_back(rows.front()); // copyable, and a vector can hold a thread
  CHECK(rows[0].source == "alpha beta gamma");
  CHECK(rows[1].source == rows[0].source);
  CHECK(!rows[0].rects_for(6, 10).empty());
  bool warm = false;
  for (const auto &line : rows[0].lines)
    for (const auto &run : line.runs)
      warm = warm || run.span.color.r == kWarm.r;
  CHECK(warm);
}

TEST(a_prepared_label_is_what_both_renderers_painted) {
  for (bool batched : {false, true}) {
    ImmTestHarness h;
    h.begin_frame();
    auto cfg = message_box();
    cfg.with_selectable_text();
    auto el = div(h.context(), mk(h.root(), 0), cfg);
    Entity &ent = el.ent();
    h.layout_only();
    FontManager &fonts = *h.render_font();
    const auto prepared =
        prepare_label(ent, fonts, h.context().theme, 600.f);
    CHECK(prepared.has_value());
    if (!prepared)
      return;
    const size_t begin = prepared->source.find("gamma");
    const size_t end = begin + 11; // "gamma delta", across the wrap
    const auto rects = prepared->rects_for(begin, end);
    const auto live = text_rects(ent, begin, end, fonts, h.context().theme,
                                 600.f);
    CHECK(rects.size() == 2);
    CHECK(rects.size() == live.size());
    for (size_t i = 0; i < std::min(rects.size(), live.size()); i++)
      check_rect(rects[i], live[i]);
    // Local geometry, screen box: moving the row moves the answer.
    const auto moved =
        prepared->rects_for(begin, end, Vector2Type{500.f, 400.f});
    check_near(moved[0].x - rects[0].x, 500.f - prepared->box.x,
               "rects follow the origin they're given");

    h.context().set_text_selection(ent.id, begin, end);
    if (batched)
      h.render_batched();
    else
      h.render();
    std::vector<DrawCall> bands, texts;
    for (const auto &call : draw_calls()) {
      if (call.entity_id != ent.id)
        continue;
      if (call.op == "text")
        texts.push_back(call);
      if ((call.op == "rectangle" || call.op == "rectangle_rounded") &&
          call.color.r == 70 && call.color.g == 130 && call.color.b == 220)
        bands.push_back(call);
    }
    fprintf(stderr, "        %s: %zu bands, %zu text calls, laid out %.0f tall\n",
            batched ? "batched" : "immediate", bands.size(), texts.size(),
            prepared->laid_out_height());
    CHECK(bands.size() == rects.size());
    for (size_t i = 0; i < std::min(bands.size(), rects.size()); i++)
      check_rect(bands[i].rect, rects[i]);
    // Every run the layout kept is a run the renderer drew, where it
    // said. A second layout would pass its own arithmetic and fail this.
    size_t runs = 0;
    for (const auto &line : prepared->lines) {
      if (!line.drawn)
        continue;
      for (const auto &run : line.runs) {
        if (run.text.empty())
          continue;
        runs++;
        bool found = false;
        for (const auto &call : texts)
          found = found || (call.text == run.text &&
                            std::fabs(call.rect.x - (prepared->box.x +
                                                     run.glyph.x)) < 0.01f &&
                            std::fabs(call.rect.y - (prepared->box.y +
                                                     run.glyph.y)) < 0.01f);
        CHECK(found);
      }
    }
    CHECK(runs > 2 && runs == texts.size());
  }
}

TEST(drawing_a_stored_layout_draws_its_runs_at_the_origin) {
  ImmTestHarness h;
  FontManager &fonts = *h.render_font();
  auto r = request();
  r.spans = {span("alpha "), span("beta gamma ", kWarm),
             span("delta epsilon")};
  const PreparedText p = prepare_text(fonts, r);

  capture::clear();
  capture::enabled() = true;
  draw_prepared_text(fonts, p, Vector2Type{100.f, 50.f});
  capture::enabled() = false;
  std::vector<DrawCall> texts;
  for (const auto &call : draw_calls())
    if (call.op == "text")
      texts.push_back(call);
  size_t runs = 0;
  for (const auto &line : p.lines)
    runs += line.runs.size();
  CHECK(texts.size() == runs && runs > 2);
  check_near(texts.front().rect.x, 100.f + p.lines[0].runs[0].glyph.x,
             "immediate origin");
  check_near(texts.front().rect.y, 50.f + p.lines[0].runs[0].glyph.y,
             "immediate origin y");

  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  collect_prepared_text(buffer, p, Vector2Type{100.f, 50.f}, 3, 7);
  CHECK(buffer.size() == runs);
  for (const auto &cmd : buffer.commands()) {
    CHECK(cmd.type == RenderPrimitiveType::Text);
    CHECK(cmd.layer == 3 && cmd.entity_id == 7);
  }
}

TEST(the_cache_answers_the_same_question_and_not_a_similar_one) {
  ImmTestHarness h;
  FontManager &fonts = *h.render_font();
  PreparedTextCache cache(2);
  auto r = request();
  r.text = "alpha beta gamma delta";
  const float tall = cache.prepare(fonts, r).laid_out_height();
  CHECK(cache.misses() == 1 && cache.hits() == 0);
  CHECK(cache.prepare(fonts, r).laid_out_height() == tall);
  CHECK(cache.hits() == 1);

  // Everything the layout read is in the key. A width is the obvious
  // one; a colour or a squeeze serving a stale height is the bug that
  // takes an afternoon.
  auto other = r;
  other.width = 110.f;
  cache.prepare(fonts, other);
  other = r;
  other.color = kWarm;
  cache.prepare(fonts, other);
  CHECK(cache.misses() == 3);
  CHECK(cache.size() == 2); // bounded, and the oldest went
  cache.prepare(fonts, r);
  CHECK(cache.misses() == 4);

  // A font reload under an existing name is the one thing that makes a
  // stored layout quietly wrong, so it misses rather than lying.
  PreparedText kept = cache.prepare(fonts, r);
  CHECK(!kept.stale());
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  CHECK(kept.stale());
  const std::uint64_t before = cache.misses();
  CHECK(!cache.prepare(fonts, r).stale());
  CHECK(cache.misses() == before + 1);
  cache.clear();
  CHECK(cache.size() == 0);
}

TEST(offsets_stay_logical_and_cover_the_visible_bytes) {
  ImmTestHarness h;
  FontManager &fonts = *h.render_font();
  auto r = request();
  r.text = "café beta gamma delta epsilon";
  const PreparedText p = prepare_text(fonts, r);
  std::set<std::pair<size_t, size_t>> seen;
  size_t glyphs = 0;
  for (const auto &line : p.lines) {
    CHECK(line.begin <= line.end && line.end <= p.source.size());
    for (const auto &run : line.runs)
      CHECK(run.begin >= line.begin && run.end <= line.end);
    for (const auto &g : line.glyphs) {
      glyphs++;
      CHECK(seen.insert({g.begin, g.end}).second);
      CHECK(g.end > g.begin);
      CHECK(p.source.compare(g.begin, g.end - g.begin, " ") != 0 ||
            g.width > 0.f);
    }
  }
  // The accented letter is one grapheme of two bytes, and a range over
  // half of it still answers with the whole glyph.
  const size_t accent = p.source.find("é");
  CHECK(accent != std::string::npos);
  const auto half = p.rects_for(accent + 1, accent + 2);
  const auto whole = p.rects_for(accent, accent + 2);
  CHECK(half.size() == 1 && whole.size() == 1);
  check_rect(half[0], whole[0]);
  CHECK(glyphs > 20);

  // A pointer aimed at a rect lands on a byte inside it.
  const auto rects = p.rects_for(accent, accent + 2);
  const size_t byte = p.byte_offset_at(
      {rects[0].x + 1.f, rects[0].y + rects[0].height * 0.5f});
  CHECK(byte == accent || byte == accent + 2);
  CHECK(p.rects_for(5, 5).empty());
  CHECK(p.rects_for(p.source.size(), p.source.size() + 20).empty());
}

TEST(a_reordered_line_needs_no_new_field) {
  // What a bidi line will look like: glyphs in the order they were
  // drawn, offsets that don't march with them. Nothing that reads a
  // PreparedText may assume the two agree, so this hands it one.
  PreparedText p;
  p.source = "abcdef";
  p.box = {0, 0, 200, 20};
  p.line_height = 20.f;
  p.spacing = 1.f;
  PreparedTextLine line;
  line.begin = 0;
  line.end = 6;
  line.rect = {10, 0, 60, 20};
  // "abc" drawn last, "def" first, each stretch left to right inside
  // itself. A range over the join is two pieces on screen.
  for (size_t i = 0; i < 3; i++)
    line.glyphs.push_back({3 + i, 4 + i, 10.f + 10.f * i, 10.f});
  for (size_t i = 0; i < 3; i++)
    line.glyphs.push_back({i, i + 1, 40.f + 10.f * i, 10.f});
  p.lines.push_back(line);

  const auto whole = p.rects_for(0, 6);
  CHECK(whole.size() == 1); // the pieces meet, so the line is one band
  const auto join = p.rects_for(2, 4);
  fprintf(stderr, "        reordered join: %zu rects at %.0f and %.0f\n",
            join.size(), join.empty() ? -1.f : join[0].x,
            join.size() > 1 ? join[1].x : -1.f);
  CHECK(join.size() == 2);
  check_near(join[0].x, 10.f, "the logical tail is on the left");
  check_near(join[1].x, 60.f, "and the logical head's end on the right");
  CHECK(p.byte_offset_at({11.f, 10.f}) == 3);
  CHECK(p.byte_offset_at({69.f, 10.f}) == 3);
}

TEST(cut_and_dropped_bytes_have_no_rect) {
  ImmTestHarness h;
  FontManager &fonts = *h.render_font();
  auto r = request(120.f);
  r.overflow = TextOverflow::Ellipsis;
  r.text = "a very long destination nobody can read";
  const PreparedText cut = prepare_text(fonts, r);
  CHECK(cut.truncated);
  CHECK(cut.lines.size() == 1);
  CHECK(cut.lines[0].end < cut.source.size());
  CHECK(cut.rects_for(cut.lines[0].end, cut.source.size()).empty());
  CHECK(cut.lines[0].runs.back().text.ends_with("..."));

  auto short_box = request(180.f);
  short_box.height = 25.f;
  short_box.text = "alpha beta gamma delta epsilon zeta eta theta";
  const PreparedText p = prepare_text(fonts, short_box);
  CHECK(p.line_count() > 2);
  // A line the scissor shaves still draws (#619), so it keeps its rects;
  // only the line whose top is past the box is dropped.
  CHECK(p.lines[0].drawn && p.lines[1].drawn && !p.lines[2].drawn);
  CHECK(!p.rects_for(p.lines[1].begin, p.lines[1].end).empty());
  // The height it wants counts the lines nobody saw; the rects don't.
  CHECK(p.laid_out_height() > p.box.height);
  CHECK(p.rects_for(p.lines[2].begin, p.lines[2].end).empty());
  CHECK(p.byte_offset_at({20.f, 500.f}) <= p.lines[1].end);
}

TEST(a_widget_the_layout_does_not_describe_answers_nothing) {
  ImmTestHarness h;
  h.begin_frame();
  auto plain = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}.with_size({pixels(100), pixels(40)}));
  h.layout_only();
  CHECK(!prepare_label(plain.ent(), *h.render_font(), h.context().theme,
                       600.f)
             .has_value());
}

int main() { return ui_test::run_registered_tests("prepared text"); }

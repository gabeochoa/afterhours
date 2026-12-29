// text_rects_test.cpp
// Where a byte range of a label landed (hanabi #51).
//
// The claim worth testing isn't any particular coordinate -- it's that
// the rects, the glyphs and the selection band are one layout. So most
// cases here render the label for real in both renderers and pin the
// rects to what was drawn: the band the renderer painted for the same
// range, and the origins of the runs the range starts and ends in. A
// second layout implementation would pass arithmetic restated from
// itself and fail these.
//
// The recording backend measures half the font size a byte, which is why
// the grapheme and letter-spacing cases install their own measure: they
// need a face that knows a glyph from a byte.

#include "ui_test_harness.h"

#include <cmath>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

namespace {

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

// A face that charges a glyph, not a byte, and charges the spacing
// between glyphs the way a real backend does.
void install_glyph_measure() {
#ifdef AFTER_HOURS_BACKEND_NONE
  set_measure_text_fn([](const char *text, float size, float spacing) {
    size_t glyphs = 0;
    for (const char *p = text; p && *p; ++p)
      if ((static_cast<unsigned char>(*p) & 0xC0) != 0x80)
        ++glyphs;
    const float joins = glyphs > 0 ? static_cast<float>(glyphs - 1) : 0.f;
    return Vector2Type{static_cast<float>(glyphs) * size * 0.5f +
                           joins * spacing,
                       size};
  });
#endif
}

struct Scene {
  std::vector<RectangleType> rects;
  std::vector<DrawCall> texts;
  std::vector<DrawCall> bands;
  RectangleType box{};
  bool truncated = false;
};

TextSpan span(const std::string &text, Color color,
              colors::FontWeight weight = colors::FontWeight::Regular) {
  return TextSpan{text, color, weight, std::nullopt};
}

ComponentConfig label_box(float w, float h, float x = 20.f, float y = 30.f) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_font(UIComponent::DEFAULT_FONT, pixels(20))
      .with_alignment(TextAlignment::Left)
      .with_text_inset(10.f, 0.f)
      .with_transparent_bg()
      .with_corner_radius(0.f)
      .with_skip_grid_snap(true);
}

Scene run(ComponentConfig cfg, size_t begin, size_t end, bool batched,
          bool select = true, bool glyph_measure = false) {
  ImmTestHarness h;
  if (glyph_measure)
    install_glyph_measure();
  h.begin_frame();
  if (select)
    cfg.with_selectable_text();
  auto el = div(h.context(), mk(h.root(), 0), cfg);
  Entity &ent = el.ent();
  h.layout_only();
  FontManager &fonts = *h.render_font();
  fonts.load_font(std::string(UIComponent::DEFAULT_FONT) + "@bold",
                  get_default_font());
  Scene out;
  out.box = ent.get<UIComponent>().rect();
  out.rects = text_rects(ent, begin, end, fonts, h.context().theme, 600.f);
  if (select && begin < end)
    h.context().set_text_selection(ent.id, begin, end);
  if (batched)
    h.render_batched();
  else
    h.render();
  out.truncated = ent.get<HasLabel>().truncated;
  for (const auto &call : draw_calls()) {
    if (call.entity_id != ent.id)
      continue;
    if (call.op == "text")
      out.texts.push_back(call);
    // The batched executor paints a plain rectangle through the rounded
    // primitive at zero roundness, so the colour is the identifier.
    if ((call.op == "rectangle" || call.op == "rectangle_rounded") &&
        call.color.r == 70 && call.color.g == 130 && call.color.b == 220)
      out.bands.push_back(call);
  }
  return out;
}

// The band the renderer painted for a range is the rects for that range,
// and both renderers draw the same runs in the same places.
Scene check_agreement(ComponentConfig cfg, size_t begin, size_t end,
                      bool glyph_measure = false) {
  Scene imm = run(cfg, begin, end, false, true, glyph_measure);
  Scene bat = run(cfg, begin, end, true, true, glyph_measure);
  CHECK(imm.rects.size() == bat.rects.size());
  CHECK(imm.bands.size() == imm.rects.size());
  CHECK(bat.bands.size() == bat.rects.size());
  CHECK(imm.texts.size() == bat.texts.size());
  CHECK(imm.truncated == bat.truncated);
  for (size_t i = 0; i < imm.rects.size(); ++i) {
    if (i < bat.rects.size())
      check_rect(bat.rects[i], imm.rects[i]);
    if (i < imm.bands.size())
      check_rect(imm.bands[i].rect, imm.rects[i]);
    if (i < bat.bands.size())
      check_rect(bat.bands[i].rect, bat.rects[i]);
  }
  for (size_t i = 0; i < std::min(imm.texts.size(), bat.texts.size()); ++i) {
    CHECK(imm.texts[i].text == bat.texts[i].text);
    check_near(bat.texts[i].rect.x, imm.texts[i].rect.x, "glyph x parity");
    check_near(bat.texts[i].rect.y, imm.texts[i].rect.y, "glyph y parity");
    check_near(bat.texts[i].rect.height, imm.texts[i].rect.height,
               "glyph size parity");
  }
  return imm;
}

const DrawCall *drawn(const Scene &s, const std::string &text) {
  for (const auto &call : s.texts)
    if (call.text == text)
      return &call;
  return nullptr;
}

} // namespace

TEST(a_styled_phrase_split_across_a_wrap_answers_with_both_lines) {
  // 16 bytes fit the 160px between the insets, so the break falls inside
  // "gamma delta" and eats the space between them. That phrase is the
  // case hanabi couldn't paint at any scroll position.
  const std::string text = "alpha beta gamma delta epsilon";
  auto cfg = label_box(180, 90)
                 .with_styled_label({
                     span("alpha ", Color{230, 230, 230, 255}),
                     span("beta gamma ", Color{255, 180, 60, 255},
                              colors::FontWeight::Bold),
                     span("delta epsilon", Color{120, 200, 255, 255}),
                 })
                 .with_text_overflow(TextOverflow::Wrap)
                 .with_line_height(pixels(30));
  const size_t begin = text.find("gamma");
  Scene s = check_agreement(cfg, begin, begin + std::string("gamma delta").size());
  CHECK(s.rects.size() == 2);
  const DrawCall *bold = drawn(s, "beta gamma");
  const DrawCall *second = drawn(s, "delta epsilon");
  CHECK(bold != nullptr && second != nullptr);
  if (s.rects.size() != 2 || !bold || !second)
    return;
  // Halfway into the bold run the renderer actually drew, then from the
  // first glyph of the next line.
  check_near(s.rects[0].x, bold->rect.x + 50.f, "band starts inside the run");
  check_near(s.rects[0].width, 50.f, "five bytes of the first line");
  check_near(s.rects[1].x, second->rect.x, "band resumes at the line");
  check_near(s.rects[1].width, 50.f, "five bytes of the second");
  // A line box tall, with the glyphs centred in the pinned row.
  check_near(s.rects[0].height, 30.f, "pinned line height");
  check_near(bold->rect.y, s.rects[0].y + 5.f, "glyphs centred in the row");
  check_near(s.rects[1].y - s.rects[0].y, 30.f, "rows stack at the pin");

  // The space the break consumed belongs to neither line.
  CHECK(run(cfg, begin + 5, begin + 6, false).rects.empty());
}

TEST(hard_breaks_and_blank_lines_keep_their_rows) {
  auto cfg = label_box(240, 120)
                 .with_label("one\n\nthree")
                 .with_line_height(pixels(30));
  Scene s = check_agreement(cfg, 0, 10);
  CHECK(s.rects.size() == 2);
  CHECK(s.texts.size() == 2);
  if (s.rects.size() == 2 && s.texts.size() == 2) {
    check_near(s.rects[0].x, s.texts[0].rect.x, "first line at its glyphs");
    check_near(s.rects[1].x, s.texts[1].rect.x, "third line at its glyphs");
    check_near(s.rects[1].y - s.rects[0].y, 60.f,
               "the blank line still takes a row");
  }
  CHECK(run(cfg, 3, 5, false).rects.empty()); // the two breaks themselves
}

TEST(alignment_inset_and_offset_are_the_renderers) {
  const auto aligned = [](TextAlignment align) {
    return label_box(240, 60)
        .with_label("hello world")
        .with_alignment(align)
        .with_text_inset(14.f, 0.f)
        .with_text_offset(6.f, 4.f);
  };
  for (TextAlignment align :
       {TextAlignment::Left, TextAlignment::Center, TextAlignment::Right}) {
    Scene s = check_agreement(aligned(align), 6, 11);
    CHECK(s.rects.size() == 1 && s.texts.size() == 1);
    if (s.rects.size() == 1 && s.texts.size() == 1)
      check_near(s.rects[0].x, s.texts[0].rect.x + 60.f,
                 "the range starts six glyphs into what was drawn");
  }

  // An over-wide right-aligned line keeps its right edge. The batched
  // executor used to clamp it to the inset, so flipping use_batched
  // showed the start of the line instead of its end.
  Scene wide = check_agreement(label_box(120, 60)
                                   .with_label("alpha beta gamma delta")
                                   .with_alignment(TextAlignment::Right),
                               17, 22);
  CHECK(wide.rects.size() == 1 && wide.texts.size() == 1);
  if (wide.rects.size() == 1 && wide.texts.size() == 1) {
    check_near(wide.rects[0].x + wide.rects[0].width,
               wide.box.x + wide.box.width - 10.f, "right edge on the inset");
    CHECK(wide.texts[0].rect.x < wide.box.x);
  }
}

TEST(letter_spacing_moves_the_rects_with_the_glyphs) {
  const auto spaced = [](float spacing) {
    return label_box(340, 60)
        .with_styled_label({span("alpha ", Color{255, 255, 255, 255}),
                            span("beta", Color{255, 180, 60, 255},
                                     colors::FontWeight::Bold)})
        .with_letter_spacing(spacing);
  };
  Scene plain = check_agreement(spaced(0.f), 6, 10, true);
  Scene wide = check_agreement(spaced(4.f), 6, 10, true);
  CHECK(plain.rects.size() == 1 && wide.rects.size() == 1);
  const DrawCall *run_plain = drawn(plain, "beta");
  const DrawCall *run_wide = drawn(wide, "beta");
  CHECK(run_plain != nullptr && run_wide != nullptr);
  if (plain.rects.empty() || wide.rects.empty() || !run_plain || !run_wide)
    return;
  check_near(plain.rects[0].x, run_plain->rect.x, "band on the drawn run");
  check_near(wide.rects[0].x, run_wide->rect.x, "and on the spaced one");
  CHECK(wide.rects[0].x > plain.rects[0].x + 10.f);
  CHECK(wide.rects[0].width > plain.rects[0].width + 10.f);
}

TEST(an_ellipsis_gives_the_cut_bytes_no_rect) {
  const std::string text = "alpha beta gamma delta epsilon";
  auto cfg = label_box(180, 60)
                 .with_styled_label({
                     span("alpha ", Color{230, 230, 230, 255}),
                     span("beta gamma delta epsilon",
                              Color{255, 180, 60, 255},
                              colors::FontWeight::Bold),
                 })
                 .with_text_overflow(TextOverflow::Ellipsis)
                 .with_alignment(TextAlignment::Center);
  Scene all = check_agreement(cfg, 0, text.size());
  CHECK(all.truncated);
  CHECK(all.rects.size() == 1);
  CHECK(!all.texts.empty());
  if (all.rects.size() != 1 || all.texts.empty())
    return;
  // Centred by what was drawn, not by the string that didn't fit.
  check_near(all.rects[0].x, all.texts.front().rect.x,
             "band starts at the first glyph");
  const std::string &last = all.texts.back().text;
  CHECK(last.size() >= 3 && last.substr(last.size() - 3) == "...");
  // The dots belong to no byte, so the band stops three glyphs short of
  // the end of the run that carries them.
  const float drawn_end = all.texts.back().rect.x +
                          static_cast<float>(last.size()) * 10.f;
  check_near(all.rects[0].x + all.rects[0].width, drawn_end - 30.f,
             "band stops where the real text does");

  const size_t cut_word = text.find("epsilon");
  CHECK(run(cfg, cut_word, text.size(), false).rects.empty());
  CHECK(run(cfg, cut_word, text.size(), true).bands.empty());
}

TEST(boundaries_clamp_and_take_the_whole_grapheme) {
  const std::string text = "a\xC3\xA9\xF0\x9F\x8E\x89"
                           "b"; // a, é, party, b
  auto cfg = label_box(240, 60).with_label(text);
  Scene whole = run(cfg, 0, text.size(), false, false, true);
  CHECK(whole.rects.size() == 1);
  // Inside the emoji's four bytes, in and out.
  Scene emoji = run(cfg, 4, 6, false, false, true);
  CHECK(emoji.rects.size() == 1);
  if (whole.rects.size() == 1 && emoji.rects.size() == 1) {
    check_near(emoji.rects[0].x, whole.rects[0].x + 21.f,
               "two glyphs and a join in");
    check_near(emoji.rects[0].width, 11.f,
               "the whole glyph and its join, once");
  }
  CHECK(run(cfg, 3, 3, false, false, true).rects.empty());
  CHECK(run(cfg, 6, 2, false, false, true).rects.empty());
  CHECK(run(cfg, 99, 140, false, false, true).rects.empty());
  Scene clamped = run(cfg, 0, 999, false, false, true);
  CHECK(clamped.rects.size() == 1);
  if (clamped.rects.size() == 1 && whole.rects.size() == 1)
    check_rect(clamped.rects[0], whole.rects[0]);
}

TEST(lines_the_box_dropped_have_no_rect) {
  auto cfg = label_box(240, 60)
                 .with_label("one\ntwo\nthree\nfour")
                 .with_line_height(pixels(30));
  Scene s = check_agreement(cfg, 0, 18);
  CHECK(s.texts.size() == 2);
  CHECK(s.rects.size() == 2);
  CHECK(s.truncated);
  CHECK(run(cfg, 8, 13, false).rects.empty());
}

TEST(auto_fit_answers_at_the_size_that_was_drawn) {
  auto cfg = ComponentConfig{}
                 .with_size({pixels(180), pixels(50)})
                 .with_absolute_position(20, 30)
                 .with_label("alpha beta")
                 .with_alignment(TextAlignment::Left)
                 .with_text_inset(10.f, 0.f)
                 .with_transparent_bg()
                 .with_skip_grid_snap(true);
  Scene s = check_agreement(cfg, 6, 10);
  CHECK(s.rects.size() == 1 && s.texts.size() == 1);
  if (s.rects.size() == 1 && s.texts.size() == 1) {
    check_near(s.rects[0].height, s.texts[0].rect.height,
               "the fitted size, not the configured one");
    check_near(s.rects[0].x,
               s.texts[0].rect.x + 3.f * s.texts[0].rect.height,
               "six fitted glyphs in");
  }
}

TEST(an_inline_object_answers_with_its_box) {
  TextSpan object{std::string(kInlineObjectText), Color{255, 255, 255, 255},
                  colors::FontWeight::Regular,
                  InlineObject{"icon:coin", 2.f, "coin"}};
  auto cfg = label_box(300, 60).with_styled_label(
      {span("pay ", Color{255, 255, 255, 255}), object,
       span(" now", Color{255, 255, 255, 255})});
  Scene s = run(cfg, 4, 7, false, true);
  CHECK(s.rects.size() == 1);
  const DrawCall *after = drawn(s, " now");
  CHECK(after != nullptr);
  if (s.rects.size() == 1 && after) {
    check_near(s.rects[0].width, 40.f, "two ems at 20px");
    check_near(s.rects[0].x + s.rects[0].width, after->rect.x,
               "the next run starts where the box ends");
  }
}

TEST(scroll_and_ancestors_move_the_rects_with_the_row) {
  for (bool batched : {false, true}) {
    ImmTestHarness h;
    h.begin_frame();
    auto view = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(260), pixels(120)})
                        .with_absolute_position(20, 30)
                        .with_overflow(Overflow::Scroll, Axis::Y)
                        .with_transparent_bg()
                        .with_skip_grid_snap(true));
    auto row = div(h.context(), mk(view.ent(), 0),
                   label_box(240, 40, 0, 70).with_label("alpha beta"));
    h.layout_only();
    FontManager &fonts = *h.render_font();
    const auto before =
        text_rects(row.ent(), 6, 10, fonts, h.context().theme, 600.f);
    view.ent().get<HasScrollView>().scroll_offset.y = 35.f;
    const auto after =
        text_rects(row.ent(), 6, 10, fonts, h.context().theme, 600.f);
    if (batched)
      h.render_batched();
    else
      h.render();
    CHECK(before.size() == 1 && after.size() == 1);
    std::vector<DrawCall> texts;
    for (const auto &call : draw_calls())
      if (call.entity_id == row.ent().id && call.op == "text")
        texts.push_back(call);
    CHECK(texts.size() == 1);
    if (before.size() == 1 && after.size() == 1 && texts.size() == 1) {
      check_near(after[0].y, before[0].y - 35.f, "the scroll took it");
      check_near(after[0].x, texts[0].rect.x + 60.f, "still on the glyphs");
      check_near(texts[0].rect.y, after[0].y + 0.f,
                 "glyphs centre a line-height row");
    }
  }
}

TEST(what_the_layout_doesnt_describe_answers_nothing) {
  ImmTestHarness h;
  h.begin_frame();
  auto unlaid = div(h.context(), mk(h.root(), 0),
                    label_box(200, 40).with_label("alpha"));
  FontManager &fonts = *h.render_font();
  const auto ask = [&](Entity &ent) {
    return text_rects(ent, 0, 5, fonts, h.context().theme, 600.f);
  };
  CHECK(ask(unlaid.ent()).empty());

  auto hidden = div(h.context(), mk(h.root(), 1),
                    label_box(200, 40, 20, 90).with_label("alpha").with_hidden(true));
  auto rotated = div(h.context(), mk(h.root(), 2),
                     label_box(200, 40, 20, 150)
                         .with_label("alpha")
                         .with_rotation(15.f));
  auto motion = div(h.context(), mk(h.root(), 3),
                    label_box(200, 40, 20, 210)
                        .with_label("alpha")
                        .with_unit_motion(TextUnitMotion{}));
  auto mark = div(h.context(), mk(h.root(), 4),
                  label_box(200, 40, 20, 270).with_label("alpha"));
  mark.ent().addComponent<HasCheckboxMark>();
  auto bare = div(h.context(), mk(h.root(), 5), label_box(200, 40, 20, 330));
  h.layout_only();
  CHECK(!ask(unlaid.ent()).empty());
  CHECK(ask(hidden.ent()).empty());
  CHECK(ask(rotated.ent()).empty());
  CHECK(ask(motion.ent()).empty());
  CHECK(ask(mark.ent()).empty());
  CHECK(ask(bare.ent()).empty());
}

TEST(a_drag_lands_on_the_bytes_it_looks_like_it_lands_on) {
  ImmTestHarness h;
  EntityHelper::registerSingleton<UIContext<TestInputAction>>(
      h.context_entity());
  auto &ctx = h.context();
  const std::string text = "alpha beta gamma delta epsilon";
  auto el = div(ctx, mk(h.root(), 0),
                label_box(180, 90)
                    .with_styled_label({
                        span("alpha ", Color{230, 230, 230, 255}),
                        span("beta gamma ", Color{255, 180, 60, 255},
                                 colors::FontWeight::Bold),
                        span("delta epsilon", Color{120, 200, 255, 255}),
                    })
                    .with_text_overflow(TextOverflow::Wrap)
                    .with_line_height(pixels(30))
                    .with_selectable_text());
  Entity &ent = el.ent();
  h.layout_only();
  FontManager &fonts = *h.render_font();
  fonts.load_font(std::string(UIComponent::DEFAULT_FONT) + "@bold",
                  get_default_font());
  // Aim at the middle of the rects the public call gives for the phrase,
  // which is the only honest way to state where the pointer is.
  const size_t begin = text.find("gamma");
  const auto rects = text_rects(ent, begin, begin + 11, fonts, ctx.theme, 600.f);
  CHECK(rects.size() == 2);
  if (rects.size() != 2)
    return;
  ResolveHitTarget<TestInputAction> hit;
  HandleSelectableText<TestInputAction> sel;
  const auto frame = [&](float mx, float my, bool down, bool pressed) {
    ctx.mouse.pos = {mx, my};
    ctx.mouse.left_down = down;
    ctx.mouse.just_pressed = pressed;
    hit.once(0.f);
    sel.once(0.016f);
    sel.for_each_with(ent, ent.get<UIComponent>(),
                      ent.get<HasSelectableText>(), 0.f);
    if (!down)
      ctx.set_active(ctx.ROOT);
  };
  frame(rects[0].x + 1.f, rects[0].y + rects[0].height * 0.5f, true, true);
  frame(rects[1].x + rects[1].width - 1.f,
        rects[1].y + rects[1].height * 0.5f, true, false);
  CHECK(ctx.selected_text() == "gamma delta");
}

TEST(the_singleton_spelling_asks_the_apps_own_fonts) {
  ImmTestHarness h;
  h.begin_frame();
  auto el = div(h.context(), mk(h.root(), 0),
                label_box(240, 60).with_label("alpha beta"));
  h.layout_only();
  FontManager &fonts = *h.render_font();
  EntityHelper::registerSingleton<FontManager>(*h.font_entity);
  const auto direct = text_rects(el.ent(), 6, 10);
  const auto explicit_rects =
      text_rects(el.ent(), 6, 10, fonts, h.context().theme, 600.f);
  CHECK(direct.size() == 1 && explicit_rects.size() == 1);
  if (direct.size() == 1 && explicit_rects.size() == 1)
    check_rect(direct[0], explicit_rects[0]);
}

int main() { return ui_test::run_registered_tests("text rects"); }

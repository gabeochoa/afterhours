// Pixel and layout cases for span decorations, shared by the raylib and
// sokol suites. Rules paint in a colour nothing else in the frame uses, so
// finding one is unambiguous; scripts are held to where their ink lands
// against the full-size letters beside them, which is the thing a caller
// actually sees going wrong.
#pragma once

#include "ui_test_harness.h"
#include <afterhours/src/capture_async.h>
#include <afterhours/src/graphics.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace text_decoration {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

inline const Color kInk{238, 240, 244, 255};
inline const Color kRule{255, 64, 64, 255};
inline const Color kScript{64, 220, 255, 255};
inline const Color kBg{24, 26, 32, 255};
inline const Color kHighlight{255, 210, 40, 255};

inline Font fixture_font() {
  static Font font = [] {
    const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                      "AtkinsonHyperlegible-Regular.ttf";
    return load_font_from_file(path.c_str(), 128);
  }();
  return font;
}

struct Frame {
  std::optional<RGBACapture> capture;
  Color pixel(int x, int y) const {
    const size_t i =
        (static_cast<size_t>(y) * capture->width + static_cast<size_t>(x)) * 4;
    return Color{capture->pixels[i], capture->pixels[i + 1],
                 capture->pixels[i + 2], capture->pixels[i + 3]};
  }
};

inline TextSpan under(std::string text, Color color = kInk) {
  TextSpan s{std::move(text), color};
  s.underline = true;
  s.decoration_color = kRule;
  return s;
}
inline TextSpan marked(std::string text, Color color = kInk,
                       Color background = kHighlight) {
  TextSpan s{std::move(text), color};
  s.background_color = background;
  return s;
}
inline TextSpan sized(std::string text, float scale, Color color = kInk) {
  TextSpan s{std::move(text), color};
  s.size_scale = scale;
  return s;
}
inline TextSpan script(std::string text, TextBaseline where,
                       Color color = kScript) {
  TextSpan s{std::move(text), color};
  s.baseline = where;
  return s;
}

inline ComponentConfig box(std::vector<TextSpan> spans, float x = 60,
                           float y = 60, float w = 680, float h = 160,
                           float font_size = 60,
                           TextOverflow overflow = TextOverflow::Clip) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_absolute_position(static_cast<int>(x), static_cast<int>(y))
      .with_corner_radius(0)
      .with_skip_grid_snap(true)
      .with_transparent_bg()
      .with_styled_label(std::move(spans))
      .with_font(UIComponent::DEFAULT_FONT, pixels(font_size))
      .with_alignment(TextAlignment::Left)
      .with_text_overflow(overflow);
}

inline Frame render(bool batched, std::vector<ComponentConfig> configs) {
  ui_test::ImmTestHarness h;
  h.begin_frame();
  for (size_t i = 0; i < configs.size(); i++)
    div(h.context(), mk(h.root(), static_cast<int>(i)), configs[i]);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, fixture_font());
  fonts.load_font(UIComponent::UNSET_FONT, fixture_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(kBg);
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  Frame frame;
  frame.capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(frame.capture.has_value());
  return frame;
}
inline Frame render(bool batched, ComponentConfig config) {
  return render(batched, std::vector<ComponentConfig>{std::move(config)});
}

struct Ink {
  int left = 1 << 20, top = 1 << 20, right = -1, bottom = -1, count = 0;
  int width() const { return right - left + 1; }
  int height() const { return bottom - top + 1; }
};
template <typename Pred> Ink find(const Frame &f, Pred pred) {
  Ink ink;
  if (!f.capture)
    return ink;
  for (int y = 0; y < f.capture->height; y++)
    for (int x = 0; x < f.capture->width; x++) {
      if (!pred(f.pixel(x, y)))
        continue;
      ink.left = std::min(ink.left, x);
      ink.top = std::min(ink.top, y);
      ink.right = std::max(ink.right, x);
      ink.bottom = std::max(ink.bottom, y);
      ink.count++;
    }
  return ink;
}
inline Ink rules(const Frame &f) {
  return find(f, [](Color c) { return c.r > 180 && c.g < 120 && c.b < 120; });
}
inline Ink letter_ink(const Frame &f) {
  return find(f, [](Color c) { return c.r > 180 && c.g > 180 && c.b > 180; });
}
inline Ink script_ink(const Frame &f) {
  return find(f, [](Color c) { return c.b > 180 && c.g > 150 && c.r < 130; });
}
// Runs of rows that contain a rule: one per laid-out line a rule crosses.
inline int rule_bands(const Frame &f) {
  int bands = 0;
  bool inside = false;
  for (int y = 0; y < f.capture->height; y++) {
    bool any = false;
    for (int x = 0; x < f.capture->width && !any; x++) {
      const Color c = f.pixel(x, y);
      any = c.r > 180 && c.g < 120 && c.b < 120;
    }
    bands += any && !inside ? 1 : 0;
    inside = any;
  }
  return bands;
}

inline bool is_highlight(Color c) {
  return c.r > 200 && c.g > 170 && c.g < 245 && c.b < 110;
}
inline Ink highlights(const Frame &f) { return find(f, is_highlight); }
// Runs of rows that contain a highlight, as rule_bands counts rules.
inline int highlight_bands(const Frame &f) {
  int bands = 0;
  bool inside = false;
  for (int y = 0; y < f.capture->height; y++) {
    bool any = false;
    for (int x = 0; x < f.capture->width && !any; x++)
      any = is_highlight(f.pixel(x, y));
    bands += any && !inside ? 1 : 0;
    inside = any;
  }
  return bands;
}

inline void check_underline(bool batched) {
  Frame f = render(batched, box({TextSpan{"HHHH ", kInk}, under("HHHH")}));
  const Ink rule = rules(f), letters = letter_ink(f);
  fprintf(stderr, "        underline rule %d..%d y %d..%d, letters %d..%d y %d..%d\n",
          rule.left, rule.right, rule.top, rule.bottom, letters.left,
          letters.right, letters.top, letters.bottom);
  CHECK(rule.count > 200);
  // Below the baseline the capitals sit on, and a rule rather than a slab.
  CHECK(rule.top > letters.bottom);
  CHECK(rule.height() >= 2 && rule.height() <= 7);
  // Only the second run is underlined, all the way to its end.
  CHECK(rule.left > letters.left + letters.width() / 3);
  CHECK(rule.right >= letters.right - 2);
  CHECK(rule.count > rule.width() * rule.height() * 3 / 4);

  // The same label without the flag paints no rule at all.
  Frame plain = render(batched, box({TextSpan{"HHHH HHHH", kInk}}));
  CHECK(rules(plain).count == 0);
}

inline void check_strikethrough(bool batched) {
  TextSpan struck{"HHHH", kInk};
  struck.strikethrough = true;
  struck.decoration_color = kRule;
  Frame f = render(batched, box({struck}));
  const Ink rule = rules(f), letters = letter_ink(f);
  fprintf(stderr, "        strike y %d..%d, letters y %d..%d\n", rule.top,
          rule.bottom, letters.top, letters.bottom);
  CHECK(rule.count > 200);
  // Through the letters: the glyphs are still there above and below it.
  CHECK(rule.top > letters.top + 6);
  CHECK(rule.bottom < letters.bottom - 6);
  CHECK(rule.right >= letters.right - 2);

  // Both rules at once is two rules, not one that won.
  TextSpan both = struck;
  both.underline = true;
  Frame two = render(batched, box({both}));
  CHECK(rule_bands(two) == 2);
}

inline void check_scripts(bool batched) {
  const auto scene = [&](TextBaseline where) {
    return render(batched, box({TextSpan{"H", kInk},
                                script("2", where), TextSpan{"H", kInk}}));
  };
  Frame up = scene(TextBaseline::Superscript);
  const Ink up_ink = script_ink(up), up_letters = letter_ink(up);
  Frame down = scene(TextBaseline::Subscript);
  const Ink down_ink = script_ink(down), down_letters = letter_ink(down);
  Frame flat = scene(TextBaseline::Normal);
  const Ink flat_ink = script_ink(flat), flat_letters = letter_ink(flat);
  fprintf(stderr,
          "        super y %d..%d h%d, sub y %d..%d, flat y %d..%d h%d, "
          "letters y %d..%d, widths %d/%d\n",
          up_ink.top, up_ink.bottom, up_ink.height(), down_ink.top,
          down_ink.bottom, flat_ink.top, flat_ink.bottom, flat_ink.height(),
          up_letters.top, up_letters.bottom, up_letters.right - up_letters.left,
          flat_letters.right - flat_letters.left);
  CHECK(up_ink.count > 100 && down_ink.count > 100 && flat_ink.count > 100);
  // Real smaller text, raised clear of the baseline.
  CHECK(up_ink.height() < flat_ink.height() * 0.85f);
  CHECK(up_ink.bottom < up_letters.bottom - 8);
  CHECK(up_ink.top <= up_letters.top + 10);
  // And lowered past it, without growing back to full size.
  CHECK(down_ink.bottom > down_letters.bottom + 3);
  CHECK(down_ink.top > down_letters.top + 10);
  CHECK(down_ink.height() < flat_ink.height() * 0.85f);
  // The neighbours closed up around it, because measurement believed it.
  CHECK(up_letters.right < flat_letters.right - 4);
  CHECK(down_letters.right < flat_letters.right - 4);
}

inline void check_wrapped_and_cut(bool batched) {
  // An underlined run that wraps gets a rule on each line it occupies.
  Frame wrapped = render(
      batched, box({TextSpan{"see the ", kInk},
                    under("long field guide to planting in poor soil")},
                   60, 60, 340, 260, 40, TextOverflow::Wrap));
  const int bands = rule_bands(wrapped);
  fprintf(stderr, "        wrapped rule bands %d\n", bands);
  CHECK(bands >= 2);
  CHECK(rules(wrapped).right <= 60 + 340);

  // A cut link keeps its rule and stays inside its box, dots included.
  Frame cut = render(batched,
                     box({under("a very long underlined destination")}, 60,
                         60, 300, 120, 40, TextOverflow::Ellipsis));
  const Ink rule = rules(cut);
  fprintf(stderr, "        ellipsised rule %d..%d (box ends 360)\n",
          rule.left, rule.right);
  CHECK(rule.count > 100);
  CHECK(rule.right <= 360);
  CHECK(rule_bands(cut) == 1);
}

inline void check_highlight(bool batched) {
  // One run marked, struck and underlined, beside plain text of the same
  // letters. The three colours separate the three layers, so the order they
  // painted in is visible rather than assumed.
  TextSpan run = marked("HHHH");
  run.underline = run.strikethrough = true;
  run.decoration_color = kRule;
  Frame f = render(batched, box({TextSpan{"HHHH ", kInk}, run}));
  const Ink band = highlights(f), letters = letter_ink(f), rule = rules(f);
  fprintf(stderr,
          "        highlight %d..%d y %d..%d, letters %d..%d y %d..%d, "
          "rules %d..%d y %d..%d\n",
          band.left, band.right, band.top, band.bottom, letters.left,
          letters.right, letters.top, letters.bottom, rule.left, rule.right,
          rule.top, rule.bottom);
  CHECK(band.count > 1000);
  // Only the second run, all the way to its end, and the rules end with it.
  CHECK(band.left > letters.left + letters.width() / 3);
  CHECK(band.right >= letters.right - 2);
  CHECK(std::abs(rule.left - band.left) <= 2);
  CHECK(std::abs(rule.right - band.right) <= 2);
  // The band holds the capitals it marks.
  CHECK(band.top <= letters.top + 2);
  CHECK(band.bottom >= letters.bottom - 2);
  // Behind the glyphs: white ink survives inside the band. Under the rules:
  // the strike runs through the letters, where the band would have erased
  // it had it painted afterwards.
  int ink_inside = 0;
  for (int y = band.top; y <= band.bottom; y++)
    for (int x = band.left; x <= band.right; x++) {
      const Color c = f.pixel(x, y);
      ink_inside += c.r > 180 && c.g > 180 && c.b > 180 ? 1 : 0;
    }
  CHECK(ink_inside > 200);
  CHECK(rule.top > letters.top + 6 && rule.top < letters.bottom);
  CHECK(rule_bands(f) == 2);

  // Adjacent highlighted runs meet. Every column of the pair carries the
  // band, so the spacing between characters isn't a stripe of page.
  Frame pair = render(batched, box({marked("HHHH"), marked("HHHH", kScript)}));
  const Ink joined_band = highlights(pair);
  int bare_columns = 0;
  for (int x = joined_band.left; x <= joined_band.right; x++) {
    bool any = false;
    for (int y = joined_band.top; y <= joined_band.bottom && !any; y++)
      any = is_highlight(pair.pixel(x, y));
    bare_columns += any ? 0 : 1;
  }
  CHECK(joined_band.count > 1000);
  CHECK(bare_columns == 0);

  // A script's band follows the script: smaller than the line, and clear
  // of the baseline its neighbours sit on.
  TextSpan raised = script("2222", TextBaseline::Superscript);
  raised.background_color = kHighlight;
  Frame sup = render(batched, box({TextSpan{"H", kInk}, raised}));
  const Ink sup_band = highlights(sup), sup_letters = letter_ink(sup);
  fprintf(stderr, "        superscript band y %d..%d h%d, letters y %d..%d\n",
          sup_band.top, sup_band.bottom, sup_band.height(), sup_letters.top,
          sup_letters.bottom);
  CHECK(sup_band.count > 200);
  CHECK(sup_band.bottom < sup_letters.bottom);
  CHECK(sup_band.height() < band.height());

  // Nothing asked for, nothing painted.
  Frame plain = render(batched, box({TextSpan{"HHHH HHHH", kInk}}));
  CHECK(highlights(plain).count == 0);
}

inline void check_highlight_wrapped_and_cut(bool batched) {
  // A pinned row taller than the face keeps the bands apart, so counting
  // them counts lines. At the measured height they'd tile into one block.
  ComponentConfig wrapped_cfg =
      box({TextSpan{"see the ", kInk},
           marked("long field guide to planting in poor soil")},
          60, 60, 340, 300, 40, TextOverflow::Wrap);
  wrapped_cfg.with_line_height(pixels(74.f));
  Frame wrapped = render(batched, wrapped_cfg);
  fprintf(stderr, "        wrapped highlight bands %d, right %d\n",
          highlight_bands(wrapped), highlights(wrapped).right);
  CHECK(highlight_bands(wrapped) >= 2);
  CHECK(highlights(wrapped).right <= 60 + 340);

  // The dots stay highlighted: the band reaches the end of the ink, rather
  // than stopping where the kept letters did.
  Frame cut = render(batched,
                     box({marked("a very long highlighted destination")}, 60,
                         60, 300, 120, 40, TextOverflow::Ellipsis));
  const Ink band = highlights(cut), letters = letter_ink(cut);
  fprintf(stderr, "        ellipsised band %d..%d, ink to %d (box ends 360)\n",
          band.left, band.right, letters.right);
  CHECK(band.count > 500);
  CHECK(band.right <= 360);
  CHECK(band.right >= letters.right - 2);
  CHECK(highlight_bands(cut) == 1);
}

inline void check_highlight_transform(bool batched) {
  // Turned with the text. A band left axis-aligned, or turned twice, would
  // leave the glyphs outside the box of yellow.
  ComponentConfig turned = box({marked("HHHHHHHH")}, 280, 280, 400, 90, 56);
  turned.with_rotation(30.f);
  Frame f = render(batched, turned);
  const Ink band = highlights(f), letters = letter_ink(f);
  fprintf(stderr,
          "        rotated band %d..%d y %d..%d, letters %d..%d y %d..%d\n",
          band.left, band.right, band.top, band.bottom, letters.left,
          letters.right, letters.top, letters.bottom);
  CHECK(band.count > 500 && letters.count > 200);
  // A flat band is one line tall, and one turned twice is far taller
  // than 30 degrees makes it. Both wrong answers shipped here once.
  CHECK(band.height() > 90 && band.height() < 215);
  CHECK(letters.left >= band.left - 3 && letters.right <= band.right + 3);
  CHECK(letters.top >= band.top - 3 && letters.bottom <= band.bottom + 3);

  // The widget's fade takes the band with it. Full-strength yellow is gone
  // and the blended colour is there instead; a styled label used to skip
  // the fade altogether.
  ComponentConfig faded = box({marked("HHHH")});
  faded.with_opacity(0.5f);
  Frame dim = render(batched, faded);
  const Ink blended = find(dim, [](Color c) {
    return c.r > 100 && c.r < 185 && c.g > 85 && c.g < 165 && c.b < 85;
  });
  fprintf(stderr, "        faded highlight %d blended px, %d full\n",
          blended.count, highlights(dim).count);
  CHECK(highlights(dim).count == 0);
  CHECK(blended.count > 500);
}

inline void check_span_size(bool batched) {
  // A run at twice the label, beside the label's own letters. It should be
  // twice the ink, standing on the same baseline rather than centred
  // against the line.
  Frame f = render(batched, box({TextSpan{"H", kInk}, sized("H", 2.f, kScript),
                                 TextSpan{"H", kInk}},
                                60, 60, 700, 220, 44));
  const Ink letters = letter_ink(f), big = script_ink(f);
  fprintf(stderr, "        big y %d..%d h%d, letters y %d..%d h%d\n", big.top,
          big.bottom, big.height(), letters.top, letters.bottom,
          letters.height());
  CHECK(big.count > 300 && letters.count > 200);
  CHECK(big.height() > letters.height() * 1.7f);
  CHECK(std::abs(big.bottom - letters.bottom) <= 3); // one baseline
  CHECK(big.top < letters.top - 20);

  // Half size on the same baseline, which is not a script: nothing raised
  // it, so its foot is where the neighbours' feet are.
  Frame small_f = render(
      batched, box({TextSpan{"H", kInk}, sized("H", 0.5f, kScript)}, 60, 60,
                   700, 180, 60));
  const Ink small = script_ink(small_f), small_letters = letter_ink(small_f);
  fprintf(stderr, "        small y %d..%d h%d, letters y %d..%d h%d\n",
          small.top, small.bottom, small.height(), small_letters.top,
          small_letters.bottom, small_letters.height());
  CHECK(small.height() < small_letters.height() * 0.7f);
  CHECK(std::abs(small.bottom - small_letters.bottom) <= 3);

  // A shift on its own keeps the size. The raised run is the same ink as
  // its neighbour, a share of the label's size higher.
  TextSpan lifted{"H", kScript};
  lifted.baseline_shift_em = -0.4f;
  Frame up_f =
      render(batched, box({TextSpan{"H", kInk}, lifted}, 60, 60, 700, 220, 60));
  const Ink up = script_ink(up_f), up_letters = letter_ink(up_f);
  fprintf(stderr, "        shifted y %d..%d h%d, letters y %d..%d h%d\n",
          up.top, up.bottom, up.height(), up_letters.top, up_letters.bottom,
          up_letters.height());
  CHECK(std::abs(up.height() - up_letters.height()) <= 3);
  CHECK(up_letters.top - up.top > 14 && up_letters.top - up.top < 34);

  // A custom script: smaller and higher than the default one beside it,
  // which is the whole reason the fields exist.
  TextSpan plain_sup = script("2", TextBaseline::Superscript, kInk);
  TextSpan custom = script("2", TextBaseline::Superscript, kScript);
  custom.size_scale = 0.5f;
  custom.baseline_shift_em = -0.55f;
  Frame sup_f = render(batched,
                       box({TextSpan{"x", kInk}, plain_sup, TextSpan{"  x", kInk},
                            custom},
                           60, 60, 700, 220, 60));
  const Ink custom_ink = script_ink(sup_f);
  CHECK(custom_ink.count > 40);
  // Its foot is clear of the x-height it hangs over.
  CHECK(custom_ink.bottom < letter_ink(sup_f).bottom - 25);
}

inline void check_line_growth(bool batched) {
  // A box sized by its own text now holds a big run and the line under it.
  // Sized to the label, the second line wouldn't have fit at all and the
  // renderer would have dropped it whole.
  Size text_dim;
  text_dim.dim = Dim::Text;
  ComponentConfig config =
      ComponentConfig{}
          .with_size(ComponentSize{pixels(620), text_dim})
          .with_absolute_position(60, 60)
          .with_corner_radius(0)
          .with_skip_grid_snap(true)
          .with_transparent_bg()
          .with_styled_label({TextSpan{"H", kInk}, sized("H", 2.f, kScript),
                              TextSpan{"\nHHHH", kRule}})
          .with_font(UIComponent::DEFAULT_FONT, pixels(44))
          .with_alignment(TextAlignment::Left);
  Frame f = render(batched, config);
  const Ink big = script_ink(f), second = rules(f), letters = letter_ink(f);
  fprintf(stderr,
          "        grown box big y %d..%d h%d, letters y %d..%d, second line "
          "y %d..%d (%d px)\n",
          big.top, big.bottom, big.height(), letters.top, letters.bottom,
          second.top, second.bottom, second.count);
  CHECK(big.height() > letters.height() * 1.7f); // not clipped to the box
  CHECK(big.top >= 58);
  CHECK(second.count > 300); // the line under it survived
  CHECK(second.top > big.bottom);

  // The same label with its rows pinned stacks at the pin instead, so the
  // second line starts far higher and the big run overflows its row the way
  // a fixed row height asks it to.
  ComponentConfig pinned =
      box({TextSpan{"H", kInk}, sized("H", 2.f, kScript),
           TextSpan{"\nHHHH", kRule}},
          60, 60, 620, 300, 44);
  pinned.with_line_height(pixels(34.f));
  Frame pin_f = render(batched, pinned);
  const Ink pin_second = rules(pin_f), pin_letters = letter_ink(pin_f);
  fprintf(stderr, "        line gap pinned %d, grown %d\n",
          pin_second.top - pin_letters.top, second.top - letters.top);
  CHECK(pin_second.count > 300);
  CHECK(pin_second.top - pin_letters.top <
        second.top - letters.top - 12);
}

inline void maybe_shot() {
  const char *path = std::getenv("AH_TEXT_DECORATION_SHOT");
  if (!path)
    return;
  const Color grey{160, 166, 180, 255};
  const Color accent{120, 190, 255, 255};
  const Color price{255, 170, 90, 255};
  TextSpan link{"field guide", accent};
  link.underline = true;
  TextSpan was{"$48", price};
  was.strikethrough = true;
  TextSpan guide{"planting in poor soil, with notes on drainage", accent};
  guide.underline = true;
  guide.decoration_color = Color{90, 120, 160, 255};
  TextSpan cut{"a very long underlined destination that won't fit", accent};
  cut.underline = true;
  Frame f = render(
      true,
      {box({TextSpan{"Span decorations", grey}}, 70, 36, 700, 44, 26),
       box({TextSpan{"Read the ", kInk}, link,
            TextSpan{" before you plant.", kInk}},
           70, 100, 760, 64, 38),
       box({TextSpan{"Was ", kInk}, was,
            TextSpan{", now $32 for the season", kInk}},
           70, 176, 760, 64, 38),
       box({TextSpan{"H", kInk}, script("2", TextBaseline::Subscript, kInk),
            TextSpan{"O and CO", kInk},
            script("2", TextBaseline::Subscript, kInk),
            TextSpan{"     x", kInk},
            script("2", TextBaseline::Superscript, kInk),
            TextSpan{" + y", kInk},
            script("2", TextBaseline::Superscript, kInk),
            TextSpan{"     note", kInk},
            script("1", TextBaseline::Superscript, accent)},
           70, 252, 760, 64, 38),
       box({TextSpan{"Wrapped links keep their rule on every line of ", kInk},
            guide},
           70, 340, 470, 170, 30, TextOverflow::Wrap),
       box({cut}, 570, 340, 330, 60, 30, TextOverflow::Ellipsis),
       box({TextSpan{"underline · strikethrough · super · sub — "
                     "measured, wrapped and cut at the size they draw at",
                     grey}},
           70, 556, 860, 40, 20)});
  CHECK(f.capture.has_value());
  if (f.capture)
    CHECK(capture_async::save_png(*f.capture, path));
}

inline void maybe_highlight_shot() {
  const char *path = std::getenv("AH_TEXT_HIGHLIGHT_SHOT");
  if (!path)
    return;
  const Color grey{160, 166, 180, 255};
  const Color accent{120, 190, 255, 255};
  const Color price{255, 170, 90, 255};
  const Color dark{38, 34, 18, 255};
  const Color yellow{246, 205, 84, 255};
  const Color mint{72, 110, 94, 255};
  TextSpan frost = marked("plant after the last frost, when the soil "
                          "has finally warmed through",
                          dark, yellow);
  TextSpan was{"in March", price};
  was.strikethrough = true;
  TextSpan link{"field guide", accent};
  link.underline = true;
  TextSpan keep = marked("the part worth keeping", kInk, mint);
  keep.underline = true;
  keep.decoration_color = accent;
  TextSpan cut = marked("a highlighted title far too long for its box", dark,
                        yellow);
  TextSpan sub = script("2", TextBaseline::Subscript, dark);
  sub.background_color = yellow;
  Frame f = render(
      true,
      {box({TextSpan{"Span highlights", grey}}, 70, 38, 700, 48, 28),
       box({TextSpan{"The guide says ", kInk}, frost,
            TextSpan{" — not ", kInk}, was,
            TextSpan{", however mild it looks. Read the ", kInk}, link,
            TextSpan{" first.", kInk}},
           70, 116, 820, 215, 40, TextOverflow::Wrap),
       box({TextSpan{"Rules cross the band: ", kInk}, keep}, 70, 372, 820, 70,
           38),
       box({cut}, 70, 470, 430, 66, 33, TextOverflow::Ellipsis),
       box({TextSpan{"and H", kInk}, sub, TextSpan{"O keeps its script", kInk}},
           540, 470, 360, 66, 33),
       box({TextSpan{"highlight · underline · strikethrough — one band per "
                     "line, dots included",
                     grey}},
           70, 580, 860, 40, 20)});
  CHECK(f.capture.has_value());
  if (f.capture)
    CHECK(capture_async::save_png(*f.capture, path));
}

inline void maybe_span_size_shot() {
  const char *path = std::getenv("AH_TEXT_SPAN_SIZE_SHOT");
  if (!path)
    return;
  const Color grey{160, 166, 180, 255};
  const Color accent{120, 190, 255, 255};
  const Color warm{255, 190, 100, 255};
  const Color dark{38, 34, 18, 255};
  TextSpan drop = sized("T", 2.6f, accent);
  TextSpan price = sized("$32", 1.9f);
  TextSpan cents = script("99", TextBaseline::Superscript, warm);
  cents.size_scale = 0.62f;
  cents.baseline_shift_em = -0.72f;
  TextSpan note = script("1", TextBaseline::Superscript, accent);
  note.size_scale = 0.5f;
  note.baseline_shift_em = -0.55f;
  TextSpan small = sized("small print that still sits on the baseline", 0.66f,
                         grey);
  TextSpan marked_big = sized("kept", 1.5f, dark);
  marked_big.background_color = Color{246, 205, 84, 255};
  Frame f = render(
      true,
      {box({TextSpan{"Span sizes and baselines", grey}}, 70, 34, 760, 48, 28),
       box({drop,
            TextSpan{"he field guide says to plant after the last frost, "
                     "when the soil has finally warmed through and the "
                     "nights have stopped arguing about it.",
                     kInk}},
           70, 104, 820, 245, 37, TextOverflow::Wrap),
       box({price, cents, TextSpan{"  for the season", kInk}}, 70, 378, 520,
           100, 40),
       box({TextSpan{"H", kInk}, script("2", TextBaseline::Subscript, kInk),
            TextSpan{"O   x", kInk},
            script("2", TextBaseline::Superscript, kInk),
            TextSpan{"   note", kInk}, note},
           590, 378, 320, 100, 40),
       box({small, TextSpan{"   and ", kInk}, marked_big}, 70, 500, 820, 78,
           36),
       box({TextSpan{"one line grows for the run that needs it — the rest "
                     "of the paragraph doesn't",
                     grey}},
           70, 584, 860, 40, 20)});
  CHECK(f.capture.has_value());
  if (f.capture)
    CHECK(capture_async::save_png(*f.capture, path));
}

// --- layout arithmetic, with a measure nobody has to guess at -------------

inline float mock(const std::string &s, const TextSpan &run) {
  return static_cast<float>(s.size()) * 10.f * text_span_size_scale(run);
}
inline std::string joined(const std::vector<TextSpan> &runs) {
  std::string out;
  for (const auto &r : runs)
    out += r.text;
  return out;
}

inline void check_layout() {
  using namespace afterhours::ui::detail;
  // A script takes less room, so the line breaks later -- and the old
  // weight-only measure still compiles and still answers full size.
  const std::vector<TextSpan> runs{
      TextSpan{"aaaa ", kInk}, script("bbbb", TextBaseline::Superscript, kInk)};
  CHECK(wrap_runs_to_width(runs, 85.f, mock).size() == 1);
  CHECK(wrap_runs_to_width(
            runs, 85.f,
            [](const std::string &s, colors::FontWeight) {
              return static_cast<float>(s.size()) * 10.f;
            })
            .size() == 2);
  const auto metrics = measure_wrapped_runs(runs, 1e9f, mock, 20.f, 24.f);
  CHECK(std::abs(metrics.width - 78.f) < 0.01f);

  // Half a link must not merge into the plain text beside it.
  const auto line = wrap_runs_to_width(
      {TextSpan{"aa", kInk}, under("bb")}, 1e9f, mock);
  CHECK(line.size() == 1 && line[0].size() == 2);
  CHECK(!line[0][0].underline && line[0][1].underline);
  CHECK(line[0][1].decoration_color.has_value());

  // The dots are measured and styled as the run they were cut from.
  TextSpan small = script("abcdefgh", TextBaseline::Superscript, kInk);
  small.underline = true;
  const auto cut = ellipsize_runs({small}, 55.f, mock);
  CHECK(joined(cut) == "abcd...");
  CHECK(cut.back().baseline == TextBaseline::Superscript);
  CHECK(cut.back().underline);
  // Nothing fits: the dots alone, still a script, and never an object.
  const auto dots = ellipsize_runs({small}, 10.f, mock);
  CHECK(joined(dots) == "..." && !dots[0].object);
  CHECK(ellipsize_runs({}, 10.f, mock).empty());

  // The wrap memo can't serve a plain label's lines to an underlined one.
  const auto key = [&](TextSpan s) {
    return wrap_memo::key_for({s}, 100.f, 20.f, 1.f, "f");
  };
  TextSpan base{"word", kInk};
  TextSpan ruled = base; ruled.underline = true;
  TextSpan struck = base; struck.strikethrough = true;
  TextSpan up = base; up.baseline = TextBaseline::Superscript;
  TextSpan tinted = ruled; tinted.decoration_color = kRule;
  CHECK(key(base) != key(ruled) && key(base) != key(struck));
  CHECK(key(base) != key(up) && key(ruled) != key(tinted));
  CHECK(base != ruled && ruled != tinted && base == base);

  // Selection geometry ends where the glyphs do.
  const std::vector<TextRunLine> lines{{
      TextSpan{"H", kInk}, script("2222", TextBaseline::Subscript, kInk)}};
  const auto rects = text_selection::selection_rects(
      lines, text_selection::Range{0, 5}, Vector2Type{0, 0}, 20.f, mock);
  CHECK(rects.size() == 1 && std::abs(rects[0].width - 38.f) < 0.01f);
  CHECK(text_selection::byte_offset_at(lines, Vector2Type{37.f, 5.f}, 20.f,
                                       mock) == 5);

  // Geometry: normal text doesn't move, scripts move by a share of the
  // label's size, and the rules sit on opposite sides of the baseline.
  const auto geom = [&](TextSpan s) {
    const float size = text_span_font_size(s, 100.f);
    return text_run_geometry(s, 100.f, 120.f, 100.f, 80.f, size,
                             size * 0.8f);
  };
  const auto flat = geom(base), raised = geom(up);
  TextSpan down = base; down.baseline = TextBaseline::Subscript;
  const auto lowered = geom(down);
  CHECK(flat.rect_y_offset == 0.f && flat.font_size == 100.f);
  CHECK(raised.font_size == 70.f && lowered.font_size == 70.f);
  CHECK(raised.baseline_y < flat.baseline_y - 20.f);
  CHECK(lowered.baseline_y > flat.baseline_y + 10.f);
  CHECK(flat.underline_y > flat.baseline_y);
  CHECK(flat.strikethrough_y < flat.baseline_y - 10.f);
  CHECK(flat.rule_thickness > 1.f);
  // A small label still gets a visible rule.
  CHECK(text_run_geometry(base, 9.f, 11.f, 9.f, 7.f, 9.f, 7.f)
            .rule_thickness == 1.f);
  CHECK(text_run_rules(base, 0, 0, 50, flat).empty());
  TextSpan both = base; both.underline = both.strikethrough = true;
  const auto two = text_run_rules(both, 10, 20, 50, flat);
  CHECK(two.size() == 2 && two[0].x == 10.f && two[0].width == 50.f);
  // An inline object is a box, whatever its span says.
  TextSpan thing = both;
  thing.object = InlineObject{"icon:coin", 1.f, "coin"};
  thing.baseline = TextBaseline::Superscript;
  CHECK(text_run_rules(thing, 0, 0, 50, geom(thing)).empty());
  CHECK(geom(thing).font_size == 100.f);
}

inline void check_highlight_layout() {
  using namespace afterhours::ui::detail;
  // Merging can't swallow a highlight, and two runs marked alike still
  // merge, because equality is what the slice compares.
  const auto line = wrap_runs_to_width(
      {TextSpan{"aa", kInk}, marked("bb"), marked("cc"),
       marked("dd", kInk, kScript)},
      1e9f, mock);
  CHECK(line.size() == 1 && line[0].size() == 3);
  CHECK(!line[0][0].background_color);
  CHECK(line[0][1].text == "bbcc" && line[0][1].background_color);
  CHECK(line[0][2].background_color &&
        line[0][2].background_color->b == kScript.b);

  // Every wrapped line's slice carries the colour it was cut from.
  const auto wrapped = wrap_runs_to_width({marked("aaaa bbbb cccc")}, 55.f,
                                          mock);
  CHECK(wrapped.size() >= 2);
  for (const auto &l : wrapped) {
    CHECK(l.size() == 1 && l[0].background_color.has_value());
  }

  // The dots join the marked run, and dots alone are still marked.
  const auto cut = ellipsize_runs({marked("abcdefgh")}, 55.f, mock);
  CHECK(joined(cut) == "ab...");
  CHECK(cut.back().background_color.has_value());
  const auto dots = ellipsize_runs({marked("abcdefgh")}, 10.f, mock);
  CHECK(joined(dots) == "..." && dots[0].background_color.has_value());

  // The memo can't serve a plain label's lines to a marked one, tell two
  // highlights apart, or confuse a transparent one with none at all.
  const auto key = [&](TextSpan s) {
    return wrap_memo::key_for({s}, 100.f, 20.f, 1.f, "f");
  };
  TextSpan base{"word", kInk};
  TextSpan yellow = marked("word");
  TextSpan blue = marked("word", kInk, kScript);
  TextSpan clear = marked("word", kInk, Color{0, 0, 0, 0});
  CHECK(key(base) != key(yellow) && key(yellow) != key(blue));
  CHECK(key(base) != key(clear));
  CHECK(base != yellow && yellow != blue && yellow == yellow);

  // The band is the run's advance by its measured extent. Normal text
  // fills the measured part of the line; a script's band is its own size,
  // sitting where its baseline put it.
  const auto geom = [&](TextSpan s) {
    const float size = text_span_font_size(s, 100.f);
    return text_run_geometry(s, 100.f, 120.f, 100.f, 80.f, size,
                             size * 0.8f);
  };
  const auto flat = geom(yellow);
  CHECK(flat.rect_y_offset == 0.f);
  CHECK(flat.extent_y == 10.f && flat.extent_height == 100.f);
  const auto band = text_run_background(yellow, 10, 20, 50, flat);
  CHECK(band && band->x == 10.f && band->y == 30.f && band->width == 50.f &&
        band->height == 100.f);
  TextSpan raised = yellow;
  raised.baseline = TextBaseline::Superscript;
  const auto up = geom(raised);
  CHECK(up.extent_height == 70.f && up.extent_y < flat.extent_y);
  CHECK(!text_run_background(base, 0, 0, 50, flat));
  CHECK(!text_run_background(yellow, 0, 0, 0, flat));
  TextSpan thing = yellow;
  thing.object = InlineObject{"icon:coin", 1.f, "coin"};
  CHECK(!text_run_background(thing, 0, 0, 50, geom(thing)));

  // Adjacent advances meet exactly, which is what the pixel case relies on.
  float total = 0.f;
  const std::vector<TextSpan> pair{marked("aa"), marked("bbb", kScript)};
  const auto offsets = text_run_offsets(pair, mock, total);
  const auto first = text_run_background(
      pair[0], offsets[0], 0, offsets[1] - offsets[0], flat);
  const auto second = text_run_background(pair[1], offsets[1], 0,
                                          total - offsets[1], flat);
  CHECK(first && second && first->x + first->width == second->x);
}

inline void check_span_size_layout() {
  using namespace afterhours::ui::detail;
  const auto geom = [](const TextSpan &s) {
    const float size = text_span_font_size(s, 100.f);
    return text_run_geometry(s, 100.f, 100.f, 100.f, 80.f, size,
                             size * 0.8f);
  };
  const TextSpan base{"word", kInk};
  const TextSpan big = sized("word", 2.f);
  TextSpan raised_big = big;
  raised_big.baseline_shift_em = -0.5f;
  TextSpan shifted = base;
  shifted.baseline_shift_em = -0.5f;

  // A big run sits on the line's baseline rather than centring against it,
  // and the normal run beside it hasn't moved by a rounding error.
  CHECK(geom(base).rect_y_offset == 0.f);
  CHECK(geom(big).font_size == 200.f);
  CHECK(geom(big).baseline_y == geom(base).baseline_y);
  CHECK(geom(big).extent_y == -80.f && geom(big).extent_height == 200.f);
  CHECK(geom(shifted).font_size == 100.f);
  CHECK(std::abs(geom(shifted).baseline_y -
                 (geom(base).baseline_y - 50.f)) < 0.01f);
  CHECK(std::abs(geom(raised_big).baseline_y -
                 (geom(base).baseline_y - 50.f)) < 0.01f);

  // The line grows by what the run needs above and below, and the nominal
  // line moves down by the part above it. Nothing big, nothing moved.
  const auto grown = text_line_metrics({base, big}, 100.f, geom);
  CHECK(grown.height == 200.f && grown.content_y_offset == 80.f);
  const auto plain = text_line_metrics({base}, 100.f, geom);
  CHECK(plain.height == 100.f && plain.content_y_offset == 0.f);
  const auto above = text_line_metrics({base, shifted}, 100.f, geom);
  CHECK(above.height == 150.f && above.content_y_offset == 50.f);
  TextSpan lowered = base;
  lowered.baseline_shift_em = 0.4f;
  const auto below = text_line_metrics({base, lowered}, 100.f, geom);
  CHECK(below.height == 140.f && below.content_y_offset == 0.f);
  CHECK(text_line_metrics({}, 100.f, geom).height == 100.f);

  // Rules count. A face with almost no descent puts its underline past the
  // measured extent, and a line that clipped it wouldn't hold the run.
  TextSpan ruled = base;
  ruled.underline = true;
  const auto tight = [](const TextSpan &s) {
    return text_run_geometry(s, 100.f, 100.f, 100.f, 95.f, 100.f, 95.f);
  };
  CHECK(text_line_metrics({ruled}, 100.f, tight).height > 110.f);

  // Scripts keep their defaults, and each field overrides its own half.
  TextSpan sup = script("2", TextBaseline::Superscript, kInk);
  CHECK(text_span_size_scale(sup) == 0.7f);
  CHECK(text_span_baseline_shift_em(sup) == -0.30f);
  sup.size_scale = 0.5f;
  CHECK(text_span_size_scale(sup) == 0.5f); // not half of 0.7
  CHECK(text_span_baseline_shift_em(sup) == -0.30f);
  sup.baseline_shift_em = -0.6f;
  CHECK(geom(sup).font_size == 50.f);
  CHECK(std::abs(geom(sup).baseline_y - (geom(base).baseline_y - 60.f)) <
        0.01f);
  // Asked back onto the line is on the line, enum notwithstanding.
  sup.size_scale = 1.f;
  sup.baseline_shift_em = 0.f;
  CHECK(text_span_sits_on_line(sup) && geom(sup).rect_y_offset == 0.f);
  CHECK(same_face(sup, base) && !same_face(big, base));
  CHECK(same_face(shifted, base)); // a shift isn't an advance

  // Nonsense counts as unset, and an object takes neither field.
  for (float bad : {0.f, -2.f, std::numeric_limits<float>::quiet_NaN(),
                    std::numeric_limits<float>::infinity()}) {
    TextSpan s = base;
    s.size_scale = bad;
    s.baseline_shift_em = std::numeric_limits<float>::quiet_NaN();
    CHECK(text_span_size_scale(s) == 1.f);
    CHECK(text_span_baseline_shift_em(s) == 0.f);
  }
  TextSpan thing = raised_big;
  thing.object = InlineObject{"icon:coin", 1.f, "coin"};
  CHECK(text_span_sits_on_line(thing) && geom(thing).font_size == 100.f);
  CHECK(text_line_metrics({thing}, 100.f, geom).height == 100.f);

  // Measurement believes the size everywhere it believed a script.
  CHECK(wrap_runs_to_width({TextSpan{"aa ", kInk}, sized("bb", 2.f)}, 65.f,
                           mock)
            .size() == 2);
  CHECK(wrap_runs_to_width({TextSpan{"aa bb", kInk}}, 65.f, mock).size() == 1);
  const auto cut = ellipsize_runs({sized("abcdefgh", 2.f)}, 100.f, mock);
  CHECK(joined(cut) == "ab...");
  CHECK(cut.back().size_scale && *cut.back().size_scale == 2.f);
  const auto line = wrap_runs_to_width(
      {TextSpan{"aa", kInk}, sized("bb", 2.f), sized("cc", 2.f), shifted},
      1e9f, mock);
  CHECK(line.size() == 1 && line[0].size() == 3);
  CHECK(line[0][1].text == "bbcc");

  // One tall line doesn't make the paragraph's other lines tall. The
  // geometry-less overload still answers the old uniform height.
  const std::vector<TextSpan> para{TextSpan{"aa\n", kInk}, sized("bb", 2.f),
                                   TextSpan{"\ncc", kInk}};
  const auto m = measure_wrapped_runs(para, 1e9f, mock, 100.f, 100.f, geom);
  CHECK(m.line_count == 3 && m.height == 400.f);
  CHECK(measure_wrapped_runs(para, 1e9f, mock, 100.f, 100.f).height == 300.f);

  // The memo tells sizes and shifts apart, including a scale of 1 from no
  // scale at all, since the cached spans carry the difference back out.
  const auto key = [&](TextSpan s) {
    return wrap_memo::key_for({s}, 100.f, 20.f, 1.f, "f");
  };
  TextSpan one = base;
  one.size_scale = 1.f;
  TextSpan zero = base;
  zero.baseline_shift_em = 0.f;
  CHECK(key(base) != key(big) && key(base) != key(shifted));
  CHECK(key(base) != key(one) && key(base) != key(zero));
  CHECK(key(shifted) != key(lowered));
  CHECK(base != big && base != shifted && base != one);

  // Selection over grown lines: the band is the line's own height, the next
  // line starts where it really starts, and a point well below the nominal
  // height is still in the tall line.
  const std::vector<TextRunLine> lines{{sized("HH", 2.f)},
                                       {TextSpan{"cc", kInk}}};
  const std::vector<TextLineMetrics> metrics{{200.f, 80.f}, {100.f, 0.f}};
  const auto rects = text_selection::selection_rects(
      lines, text_selection::Range{0, 5}, Vector2Type{0, 0}, metrics, mock);
  CHECK(rects.size() == 2);
  CHECK(rects[0].height == 200.f && rects[0].width == 40.f);
  CHECK(rects[1].y == 200.f && rects[1].height == 100.f);
  CHECK(text_selection::byte_offset_at(lines, Vector2Type{39.f, 150.f},
                                       metrics, mock) == 2);
  CHECK(text_selection::byte_offset_at(lines, Vector2Type{0.f, 250.f},
                                       metrics, mock) == 3);
  CHECK(text_selection::byte_offset_at(lines, Vector2Type{19.f, 999.f},
                                       metrics, mock) == 5);
  // Metrics that don't match the lines don't get guessed at.
  CHECK(text_selection::selection_rects(lines, text_selection::Range{0, 5},
                                        Vector2Type{0, 0},
                                        std::vector<TextLineMetrics>{}, mock)
            .empty());
  CHECK(text_selection::byte_offset_at(
            lines, Vector2Type{0.f, 0.f}, std::vector<TextLineMetrics>{},
            mock) == 0);

  // A prefix measures same-size stretches as one string, so the spacing a
  // backend charges between characters survives a colour boundary. Summing
  // the runs would answer 44 here and end the band short of the glyphs.
  const auto spaced = [](const std::string &s, const TextSpan &run) {
    const float n = static_cast<float>(s.size());
    return (n * 10.f + (n > 0.f ? (n - 1.f) * 2.f : 0.f)) *
           text_span_size_scale(run);
  };
  const std::vector<TextRunLine> coloured{
      {TextSpan{"aa", kInk}, TextSpan{"bb", kScript}}};
  const auto band = text_selection::selection_rects(
      coloured, text_selection::Range{0, 4}, Vector2Type{0, 0}, 20.f, spaced);
  CHECK(band.size() == 1 && band[0].width == 46.f);
}


inline void check_box_sizing() {
  const auto width = [](std::vector<TextSpan> spans) {
    Size text_dim;
    text_dim.dim = Dim::Text;
    ui_test::ImmTestHarness h;
    div(h.context(), mk(h.root(), 0),
        ComponentConfig{}
            .with_styled_label(std::move(spans))
            .with_font_size(pixels(20.f))
            .with_size(ComponentSize{text_dim, text_dim})
            .with_debug_name("sized"));
    h.layout_only();
    UIComponent *c = h.find("sized");
    return c ? c->rect().width : -1.f;
  };
  const float flat = width({TextSpan{"H2222O", kInk}});
  const float sub = width({TextSpan{"H", kInk},
                           script("2222", TextBaseline::Subscript, kInk),
                           TextSpan{"O", kInk}});
  fprintf(stderr, "        Dim::Text flat %.1f, subscript %.1f\n", flat, sub);
  CHECK(flat > 0.f && sub > 0.f && sub < flat - 5.f);

  // The box a big run gets. The harness measures a line at its font size
  // and knows no face, so the ascent is the layout's 0.8 fallback: a run
  // at twice a 20px label reaches 16 above the nominal line and 4 below
  // it, and the box is the 40 it needs rather than the 20 it used to get.
  const auto rect_of = [](ComponentConfig config) {
    ui_test::ImmTestHarness h;
    div(h.context(), mk(h.root(), 0), config.with_debug_name("sized"));
    h.layout_only();
    UIComponent *c = h.find("sized");
    return c ? c->rect() : RectangleType{-1.f, -1.f, -1.f, -1.f};
  };
  Size text_dim;
  text_dim.dim = Dim::Text;
  const auto config_for = [&](std::vector<TextSpan> spans) {
    return ComponentConfig{}
        .with_styled_label(std::move(spans))
        .with_font_size(pixels(20.f))
        .with_size(ComponentSize{text_dim, text_dim});
  };
  const auto plain_box = rect_of(config_for({TextSpan{"HHO", kInk}}));
  const ComponentConfig big_config =
      config_for({TextSpan{"H", kInk}, sized("H", 2.f), TextSpan{"O", kInk}});
  const auto big_box = rect_of(big_config);
  TextSpan raised{"H", kInk};
  raised.baseline_shift_em = -0.5f;
  const auto raised_box = rect_of(config_for({TextSpan{"H", kInk}, raised}));
  const auto para_box = rect_of(config_for(
      {TextSpan{"aa\n", kInk}, sized("bb", 2.f), TextSpan{"\ncc", kInk}}));
  ComponentConfig pinned = big_config;
  pinned.with_line_height(pixels(30.f));
  const auto pinned_box = rect_of(pinned);
  fprintf(stderr,
          "        Dim::Text heights plain %.1f big %.1f raised %.1f para "
          "%.1f pinned %.1f, big width %.1f\n",
          plain_box.height, big_box.height, raised_box.height,
          para_box.height, pinned_box.height, big_box.width);
  CHECK(plain_box.height == 20.f);
  CHECK(big_box.height == 40.f && big_box.width > plain_box.width);
  CHECK(raised_box.height == 30.f);
  // Only the tall line is tall.
  CHECK(para_box.height == 80.f);
  // A pinned row is the caller's row, big run or not.
  CHECK(pinned_box.height == 30.f);

  // measure_config promises the layout's answer, so it has to grow too.
  ui_test::ImmTestHarness h;
  const auto measured = measure_config(big_config, 500.f);
  fprintf(stderr, "        measure_config big %.1fx%.1f\n", measured.size.x,
          measured.size.y);
  CHECK(measured.size.y == 40.f);
  CHECK(std::abs(measured.size.x - big_box.width) < 0.5f);
}

} // namespace text_decoration

TEST(layout_believes_scripts_and_rules) { text_decoration::check_layout(); }
TEST(box_sized_to_a_script_is_narrower) { text_decoration::check_box_sizing(); }
TEST(underline_immediate) { text_decoration::check_underline(false); }
TEST(underline_batched) { text_decoration::check_underline(true); }
TEST(strikethrough_immediate) { text_decoration::check_strikethrough(false); }
TEST(strikethrough_batched) { text_decoration::check_strikethrough(true); }
TEST(scripts_immediate) { text_decoration::check_scripts(false); }
TEST(scripts_batched) { text_decoration::check_scripts(true); }
TEST(wrapped_and_ellipsised_immediate) {
  text_decoration::check_wrapped_and_cut(false);
}
TEST(wrapped_and_ellipsised_batched) {
  text_decoration::check_wrapped_and_cut(true);
  text_decoration::maybe_shot();
}
TEST(highlight_layout) { text_decoration::check_highlight_layout(); }
TEST(highlight_immediate) { text_decoration::check_highlight(false); }
TEST(highlight_batched) { text_decoration::check_highlight(true); }
TEST(highlight_wrapped_and_cut_immediate) {
  text_decoration::check_highlight_wrapped_and_cut(false);
}
TEST(highlight_wrapped_and_cut_batched) {
  text_decoration::check_highlight_wrapped_and_cut(true);
}
TEST(highlight_transform_immediate) {
  text_decoration::check_highlight_transform(false);
}
TEST(highlight_transform_batched) {
  text_decoration::check_highlight_transform(true);
  text_decoration::maybe_highlight_shot();
}
TEST(span_size_layout) { text_decoration::check_span_size_layout(); }
TEST(span_size_immediate) { text_decoration::check_span_size(false); }
TEST(span_size_batched) { text_decoration::check_span_size(true); }
TEST(line_growth_immediate) { text_decoration::check_line_growth(false); }
TEST(line_growth_batched) {
  text_decoration::check_line_growth(true);
  text_decoration::maybe_span_size_shot();
}

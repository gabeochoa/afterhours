#pragma once

// A text layout a caller can keep.
//
// detail::LabelLayout answers for the frame that asked, on purpose: its
// lines point into the wrap memo and a plain line points into the
// caller's string, so asking every frame doesn't copy the text. That's
// the right shape for a renderer and the wrong one for a transcript,
// which has to know how tall a message came out before it builds the
// message, then wants the same answer again when the row scrolls back
// in. Hand-rolling that second layout is how hanabi #68 happened: the
// measure pass and the draw each kept their own copy of the constants,
// every user message measured 3px shorter than it drew, and nothing
// could say so.
//
// PreparedText is the owning copy of the same layout. It holds the
// source, the spans, the lines, the runs and a box a grapheme, all in
// coordinates local to the box it was prepared for, so it can sit in a
// vector, be copied, outlive the string it came from and be drawn
// somewhere else later without wrapping again. Preparing goes through
// detail::layout_label(), which means there's still one layout in the
// library; this file only decides what to keep of it.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <list>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../../measure_memo.h"
#include "label_layout.h"

namespace afterhours {
namespace ui {

// What to prepare. Spans win over text when both are set, the way a
// styled label works, and offsets then index the spans joined.
//
// Width has to be a real width, because a wrap without one isn't a
// question with an answer. Height may be zero, which means "as tall as
// the text needs": the lines start at the top of the box and the box
// comes back the height they took. That's the measure a virtual list
// wants, and it's why prepared text doesn't need a widget to exist.
struct PreparedTextRequest {
  std::string text;
  std::vector<TextSpan> spans;
  float width = 0.f;
  float height = 0.f; // 0: as tall as it needs
  std::string font;   // empty: the manager's active font
  float font_size = 0.f; // 0: auto-fit, as a label does
  colors::FontWeight weight = colors::FontWeight::Regular;
  Color color{255, 255, 255, 255}; // plain text only; spans carry theirs
  TextAlignment alignment = TextAlignment::Left;
  TextOverflow overflow = TextOverflow::Clip;
  std::optional<Vector2Type> inset; // unset: the theme's text inset
  float letter_spacing = 0.f;
  TextAdvance advance;
  float line_height = 0.f; // 0: the face's own
  TextEffects effects;
};

// One run as it painted, owning everything it names. `text` can run past
// `end` by an ellipsis, which belongs to no source byte.
struct PreparedTextRun {
  TextSpan span;
  std::string text;
  std::string font_name;
  size_t begin = 0; // logical source bytes, not visual neighbours
  size_t end = 0;
  RectangleType rect{};
  Vector2Type glyph{};
  float measured_height = 0.f;
  // The run's own size, spacing and share of its line, plus the band and
  // rules it paints, local like everything else here.
  float font_size = 0.f;
  float spacing = 1.f;
  float advance = 0.f;
  std::optional<RectangleType> background;
  Color background_color{};
  std::vector<RectangleType> rules;
  Color decoration_color{};
  TextEffects effects;
  [[nodiscard]] bool object() const { return span.object.has_value(); }
};

// One grapheme's visual box against its logical source bytes. This pair
// is the whole bidi contract: runs and graphemes stay in the order they
// were drawn, their offsets stay logical, and nothing here assumes the
// two increase together. A reordered line needs no new field, only runs
// whose offsets don't march left to right.
struct PreparedTextGrapheme {
  size_t begin = 0;
  size_t end = 0;
  float x = 0.f;
  float width = 0.f;
};

struct PreparedTextLine {
  size_t begin = 0;
  size_t end = 0;
  RectangleType rect{};
  std::vector<PreparedTextRun> runs;         // visual order
  std::vector<PreparedTextGrapheme> glyphs; // visual order
  bool drawn = true; // false: its top is past the box, so nobody can see it
};

struct PreparedText {
  std::string source;
  std::vector<PreparedTextLine> lines;
  // The box this was prepared for. Its origin is where that box was --
  // zero for a request, the screen for a widget -- and every rect in
  // here is local to it, so a stored layout doesn't go stale when its
  // row moves. Pass an origin to rects_for() or the draw calls to put
  // it somewhere.
  RectangleType box{};
  Vector2Type inset{};
  float font_size = 0.f;
  float line_height = 0.f;
  float spacing = 1.f;
  TextAdvance advance;
  bool text_fits = true;
  bool truncated = false;
  // The measurement generation this was prepared under. A font reload
  // under an existing name moves it, which is the one thing that can
  // make a stored layout quietly wrong.
  std::uint64_t font_generation = 0;

  [[nodiscard]] bool empty() const { return lines.empty(); }
  [[nodiscard]] bool stale() const {
    return font_generation != measure_memo::generation();
  }
  [[nodiscard]] size_t line_count() const { return lines.size(); }

  // How tall the text came out: every line, including the ones a short
  // box dropped, because "how much room does this want" is the question
  // a list asks before it knows the box.
  [[nodiscard]] float laid_out_height() const {
    float total = 0.f;
    for (const PreparedTextLine &line : lines)
      total += line.rect.height;
    return total;
  }
  // The box the text wants. Width is the widest line's advance plus the
  // insets the layout reserved, which is what a bubble hugging its text
  // needs and what a bare line width would come up short by; an
  // over-wide clipped line answers past the width it was given, since
  // that's the truth about it. Effects that paint past the advance
  // aren't in here, the way they aren't in a Dim::Text box.
  [[nodiscard]] Vector2Type laid_out_size() const {
    float widest = 0.f;
    for (const PreparedTextLine &line : lines)
      widest = std::max(widest, line.rect.width);
    return {lines.empty() ? 0.f : widest + 2.f * inset.x,
            laid_out_height()};
  }

  // Byte-range rects, one a visual stretch it touches, following the
  // rules text_rects() documents: graphemes whole, breaks contributing
  // nothing, cut and dropped bytes answering nothing. It reads the
  // stored grapheme boxes rather than measuring again, so it needs no
  // FontManager and can't disagree with the glyphs it was prepared
  // from. Stretches that meet merge, which makes an ordinary line one
  // rect and leaves a bidi line as the several pieces it really is.
  [[nodiscard]] std::vector<RectangleType>
  rects_for(size_t begin, size_t end, Vector2Type origin) const {
    std::vector<RectangleType> out;
    if (begin >= end || source.empty())
      return out;
    begin = std::min(begin, source.size());
    end = std::min(end, source.size());
    if (begin >= end)
      return out;
    const float join = std::max(1.f, spacing) + 0.5f;
    for (const PreparedTextLine &line : lines) {
      if (!line.drawn)
        continue;
      std::vector<std::pair<float, float>> stretches;
      for (const PreparedTextGrapheme &g : line.glyphs)
        if (g.end > begin && g.begin < end)
          stretches.push_back({g.x, g.x + g.width});
      std::sort(stretches.begin(), stretches.end());
      for (const auto &[x0, x1] : stretches) {
        if (!out.empty() && out.back().y == origin.y + line.rect.y &&
            x0 - (out.back().x - origin.x + out.back().width) <= join)
          out.back().width =
              std::max(out.back().width, x1 - (out.back().x - origin.x));
        else
          out.push_back({origin.x + x0, origin.y + line.rect.y,
                         std::max(0.f, x1 - x0), line.rect.height});
      }
    }
    return out;
  }
  [[nodiscard]] std::vector<RectangleType> rects_for(size_t begin,
                                                      size_t end) const {
    return rects_for(begin, end, Vector2Type{box.x, box.y});
  }

  // Which logical byte a local point lands on. Above the first drawn
  // line and below the last clamp to those lines; on a reordered line
  // the nearest visual caret wins, since that's what the pointer aimed
  // at.
  [[nodiscard]] size_t byte_offset_at(Vector2Type point) const {
    const PreparedTextLine *chosen = nullptr;
    for (const PreparedTextLine &line : lines) {
      if (!line.drawn)
        continue;
      chosen = &line;
      if (point.y < line.rect.y + line.rect.height)
        break;
    }
    if (!chosen)
      return 0;
    size_t best = chosen->begin;
    float best_dist = 1e30f;
    const auto consider = [&](size_t byte, float x) {
      const float dist = std::abs(point.x - x);
      if (dist < best_dist) {
        best_dist = dist;
        best = byte;
      }
    };
    if (chosen->glyphs.empty())
      consider(chosen->begin, chosen->rect.x);
    for (const PreparedTextGrapheme &g : chosen->glyphs) {
      consider(g.begin, g.x);
      consider(g.end, g.x + g.width);
    }
    return best;
  }
};

namespace detail {

// Fill in what the request left to the theme and the manager, so a cache
// key describes the layout that happened rather than the spelling that
// asked for it.
inline PreparedTextRequest normalize_prepared(FontManager &fonts,
                                              PreparedTextRequest req) {
  if (req.font.empty())
    req.font = fonts.active_font;
  if (!req.inset)
    req.inset = default_text_inset();
  return req;
}

// Keep a frame's layout. `local` is the box origin to subtract, and
// `box` is what the result reports; they differ when the caller asked
// for as much height as the text needs.
inline PreparedText own_label_layout(FontManager &fonts,
                                     const LabelLayout &layout,
                                     RectangleType box, Vector2Type local) {
  PreparedText out;
  out.source = std::string(layout.source);
  out.box = box;
  out.inset = layout.inset;
  out.font_size = layout.font_size;
  out.line_height = layout.line_height;
  out.spacing = layout.spacing;
  out.advance = layout.advance;
  out.text_fits = layout.text_fits;
  out.truncated = layout.truncated;
  out.font_generation = measure_memo::generation();
  for (const LaidOutLine &line : layout.lines) {
    PreparedTextLine kept;
    kept.begin = line.begin;
    kept.end = line.end;
    kept.rect = {line.rect.x - local.x, line.rect.y - local.y,
                 line.rect.width, line.rect.height};
    kept.drawn = line.drawn;
    for (const LaidOutRun &run : line.runs) {
      PreparedTextRun own;
      // A plain line has no span behind it; give it the one it drew as,
      // so a stored run always names its colour and weight.
      own.span = run.span ? *run.span
                          : TextSpan{std::string(run.text), run.color,
                                     colors::FontWeight::Regular,
                                     std::nullopt};
      own.span.text = std::string(run.text);
      own.span.color = run.color;
      own.text = std::string(run.text);
      own.font_name = run.font_name;
      own.begin = run.begin;
      own.end = run.end;
      own.rect = {run.rect.x - local.x, run.rect.y - local.y, run.rect.width,
                  run.rect.height};
      own.glyph = {run.glyph.x - local.x, run.glyph.y - local.y};
      own.measured_height = run.measured_height;
      own.font_size = run.font_size;
      own.spacing = run.spacing;
      own.advance = run.advance;
      const auto local_rect = [&](RectangleType r) {
        return RectangleType{r.x - local.x, r.y - local.y, r.width, r.height};
      };
      if (run.background)
        own.background = local_rect(*run.background);
      own.background_color = run.background_color;
      for (const RectangleType &rule : run.rules)
        own.rules.push_back(local_rect(rule));
      own.decoration_color = run.decoration_color;
      own.effects = run.effects;
      // A box a grapheme, measured inside the run that painted it the
      // way LabelLayout::x_at measures, because the runs really are
      // drawn one call each. This is the expensive part of preparing --
      // a prefix measurement a grapheme -- and it's what buys rects and
      // carets later with no FontManager and no second layout.
      const auto x_at = [&](size_t byte) {
        if (own.object())
          return byte <= own.begin ? own.rect.x
                                   : own.rect.x + own.rect.width;
        const std::string prefix =
            own.text.substr(0, std::min(byte, own.end) - own.begin);
        return own.rect.x +
               measure_with_tabular(
                   prefix, out.advance.tabular_numbers,
                   [&](const std::string &one) {
                     return measure_text(fonts.get_font(own.font_name),
                                         one.c_str(), own.font_size,
                                         own.spacing);
                   })
                       .x *
                   layout.horizontal_scale;
      };
      for (size_t i = own.begin; i < own.end;) {
        const size_t next =
            own.object() ? own.end
                         : std::min(own.end, next_grapheme_end(out.source, i));
        const float x0 = x_at(i), x1 = x_at(next);
        kept.glyphs.push_back(
            {i, next, std::min(x0, x1), std::abs(x1 - x0)});
        i = next;
      }
      kept.runs.push_back(std::move(own));
    }
    out.lines.push_back(std::move(kept));
  }
  return out;
}

} // namespace detail

/// Lay text out once and keep it. Empty when the width isn't a width or
/// the text is; a caller sizing a row would rather see nothing than a
/// plausible height for a box that can't exist.
///
/// The layout is the label layout, so wrapping, ellipsis, alignment,
/// insets, letter spacing, pinned line height, styled weights, inline
/// objects and the squeeze all answer here exactly as they do on screen.
/// It costs a prefix measurement a grapheme on top of that layout, which
/// is the trade: prepare when the text or the width changes, and draw,
/// measure and hit-test the result as often as you like.
[[nodiscard]] inline PreparedText prepare_text(FontManager &fonts,
                                               PreparedTextRequest request) {
  request = detail::normalize_prepared(fonts, std::move(request));
  if (!(request.width > 0.f) || !std::isfinite(request.width))
    return {};
  const bool as_tall_as_needed = !(request.height > 0.f);
  // Tall enough that nothing drops and auto-fit answers against the
  // width alone. The centring that comes with it is subtracted below.
  const float height = as_tall_as_needed ? 1e6f : request.height;
  detail::LabelLayoutRequest req;
  req.text = &request.text;
  req.spans = request.spans.empty() ? nullptr : &request.spans;
  req.rect = {0.f, 0.f, request.width, height};
  req.alignment = request.alignment;
  req.overflow = request.overflow;
  req.inset = *request.inset;
  req.explicit_font_size = request.font_size;
  req.letter_spacing = request.letter_spacing;
  req.advance = request.advance;
  req.line_height_px = request.line_height;
  req.effects = request.effects;
  req.base_font = request.font;
  req.component_weight = request.weight;
  req.plain_color = request.color;
  req.report_overflow = false;
  const detail::LabelLayout layout = detail::layout_label(fonts, req);
  Vector2Type local{0.f, 0.f};
  if (as_tall_as_needed && !layout.lines.empty())
    local.y = layout.lines.front().rect.y;
  PreparedText out = detail::own_label_layout(
      fonts, layout, {0.f, 0.f, request.width, height}, local);
  if (as_tall_as_needed) {
    out.box.height = out.laid_out_height();
    // The tall box fitted by construction, and reporting that would
    // hide a line too wide for the width it was actually given.
    out.text_fits =
        out.laid_out_size().x <= request.width + 0.5f || out.lines.empty();
  }
  return out;
}

/// A widget's label as it came out, kept. The same guards text_rects()
/// applies, for the same reason: empty rather than plausible for
/// anything the label layout doesn't describe. Ask after layout; the
/// answer is local to the widget's box, with that box's screen origin in
/// `box`, so it stays true when the row scrolls. Ancestor opacity isn't
/// in the snapshot -- the colours are the label's own.
[[nodiscard]] inline std::optional<PreparedText>
prepare_label(const Entity &entity, FontManager &fonts, const Theme &theme,
              float screen_height) {
  if (!entity.has<HasLabel>() || !entity.has<UIComponent>() ||
      entity.has<HasCheckboxMark>() || entity.has<HasTextUnitMotion>() ||
      entity.has<HasDragPreview>() || detail::is_hidden_for_render(entity))
    return std::nullopt;
  const UIComponent &cmp = entity.get<UIComponent>();
  if (cmp.computed[Axis::X] <= 0.f || cmp.computed[Axis::Y] <= 0.f)
    return std::nullopt;
  const detail::LabelScreenBox where =
      detail::label_screen_box(entity, cmp, theme.ui_scale);
  if (where.rotation != 0.f || where.draw_rect.width <= 0.f ||
      where.draw_rect.height <= 0.f)
    return std::nullopt;
  const HasLabel &label = entity.get<HasLabel>();
  const Theme &label_theme = detail::theme_for(entity, theme);
  const detail::LabelLayout layout = detail::layout_entity_label(
      entity, fonts, theme, screen_height, where.draw_rect,
      detail::resolve_label_color(label, label_theme), label.effects(),
      false);
  // layout.box carries the text offset, which is part of where the text
  // is; local still means the widget's own box.
  return detail::own_label_layout(fonts, layout, where.draw_rect,
                                  Vector2Type{where.draw_rect.x,
                                              where.draw_rect.y});
}

namespace detail {

// Two hashes over everything the layout read, the way measure_memo keys
// a measurement: a hit has to match both, so one collision can't serve
// another message's height.
struct PreparedKey {
  std::uint64_t hash = 0;
  std::uint64_t check = 0;
  bool operator==(const PreparedKey &) const = default;
};
struct PreparedKeyHash {
  std::size_t operator()(const PreparedKey &k) const {
    return static_cast<std::size_t>(k.hash ^ (k.check << 1));
  }
};

inline PreparedKey prepared_key(const FontManager &fonts,
                                const PreparedTextRequest &r) {
  std::uint64_t h = 1469598103934665603ull, c = 1099511628211ull;
  const auto mix = [&](std::uint64_t v) {
    h ^= v;
    h *= 1099511628211ull;
    c *= 1469598103934665603ull ^ 0x9e3779b97f4a7c15ull;
    c ^= v + 0x9e3779b97f4a7c15ull + (c << 6) + (c >> 2);
  };
  const auto text = [&](std::string_view s) {
    for (unsigned char ch : s)
      mix(ch);
    mix(0xff);
  };
  const auto real = [&](float v) { mix(std::bit_cast<std::uint32_t>(v)); };
  const auto color = [&](Color v) {
    mix(v.r | (v.g << 8) | (v.b << 16) | (static_cast<std::uint64_t>(v.a) << 24));
  };
  // A different manager is a different set of faces behind the same names.
  mix(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&fonts)));
  text(r.text);
  for (const TextSpan &s : r.spans) {
    text(s.text);
    color(s.color);
    mix(static_cast<std::uint64_t>(s.weight));
    text(s.face);
    mix(s.italic ? 1 : 0);
    mix(static_cast<std::uint64_t>(s.baseline));
    mix((s.underline ? 1 : 0) | (s.strikethrough ? 2 : 0));
    mix(s.decoration_color ? 1 : 0);
    if (s.decoration_color)
      color(*s.decoration_color);
    mix(s.background_color ? 1 : 0);
    if (s.background_color)
      color(*s.background_color);
    mix(s.size_scale ? 1 : 0);
    if (s.size_scale)
      real(*s.size_scale);
    mix(s.baseline_shift_em ? 1 : 0);
    if (s.baseline_shift_em)
      real(*s.baseline_shift_em);
    if (s.object) {
      text(s.object->key);
      text(s.object->alt);
      real(s.object->width_em);
    }
  }
  real(r.width);
  real(r.height);
  text(r.font);
  real(r.font_size);
  mix(static_cast<std::uint64_t>(r.weight));
  color(r.color);
  mix(static_cast<std::uint64_t>(r.alignment));
  mix(static_cast<std::uint64_t>(r.overflow));
  real(r.inset ? r.inset->x : 0.f);
  real(r.inset ? r.inset->y : 0.f);
  real(r.letter_spacing);
  mix(r.advance.letter_spacing_em ? 1 : 0);
  if (r.advance.letter_spacing_em)
    real(*r.advance.letter_spacing_em);
  mix(r.advance.tabular_numbers ? 1 : 0);
  real(r.line_height);
  const TextEffects &e = r.effects;
  real(e.horizontal_scale);
  mix(e.shadow ? 1 : 0);
  if (e.shadow) {
    color(e.shadow->color);
    real(e.shadow->offset_x);
    real(e.shadow->offset_y);
    real(e.shadow->blur_radius);
  }
  mix(e.gradient ? 1 : 0);
  if (e.gradient) {
    color(e.gradient->from);
    color(e.gradient->to);
    mix(e.gradient->horizontal ? 1 : 0);
  }
  mix(e.chromatic ? 1 : 0);
  if (e.chromatic) {
    color(e.chromatic->first);
    color(e.chromatic->second);
    real(e.chromatic->offset_x);
    real(e.chromatic->offset_y);
  }
  return {h, c};
}

} // namespace detail

// A bounded LRU of prepared layouts, for the screen that asks the same
// messages the same width every frame. It's the caller's to own rather
// than the library's, because how many messages are worth keeping is
// the app's answer, and a hidden global would keep a closed
// conversation's text alive.
//
// A font reload doesn't need the caller to clear it: entries prepared
// under an older measurement generation miss and prepare again.
struct PreparedTextCache {
  explicit PreparedTextCache(std::size_t capacity = 256)
      : capacity_(capacity) {}

  // The reference is the cache's, so an eviction ends it. Copy the
  // value if a row wants to keep its own.
  const PreparedText &prepare(FontManager &fonts,
                              PreparedTextRequest request) {
    request = detail::normalize_prepared(fonts, std::move(request));
    const detail::PreparedKey key = detail::prepared_key(fonts, request);
    if (auto it = index_.find(key); it != index_.end()) {
      if (!it->second->text.stale()) {
        lru_.splice(lru_.begin(), lru_, it->second);
        hits_++;
        return lru_.front().text;
      }
      lru_.erase(it->second);
      index_.erase(it);
    }
    misses_++;
    PreparedText prepared = prepare_text(fonts, std::move(request));
    if (capacity_ == 0) {
      uncached_ = std::move(prepared);
      return uncached_;
    }
    while (index_.size() >= capacity_) {
      index_.erase(lru_.back().key);
      lru_.pop_back();
    }
    lru_.push_front({key, std::move(prepared)});
    index_[key] = lru_.begin();
    return lru_.front().text;
  }

  [[nodiscard]] std::size_t size() const { return index_.size(); }
  [[nodiscard]] std::uint64_t hits() const { return hits_; }
  [[nodiscard]] std::uint64_t misses() const { return misses_; }
  void clear() {
    lru_.clear();
    index_.clear();
  }

private:
  struct Entry {
    detail::PreparedKey key;
    PreparedText text;
  };
  std::size_t capacity_;
  std::list<Entry> lru_;
  std::unordered_map<detail::PreparedKey, std::list<Entry>::iterator,
                     detail::PreparedKeyHash>
      index_;
  PreparedText uncached_;
  std::uint64_t hits_ = 0, misses_ = 0;
};

} // namespace ui
} // namespace afterhours

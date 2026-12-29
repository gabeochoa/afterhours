#pragma once

// Where a label's text lands, computed once and shared by everyone who
// needs the answer.
//
// This used to live inside the two renderers, in two copies that had
// already drifted: the batched path aligned ellipsised text by what it
// drew and clamped an over-wide right-aligned line to the inset, while
// the immediate path aligned by the full string and let the line keep
// its right edge; one resolved a styled run's weight against the
// component, the other against whichever face happened to be active.
// Selection kept a third, plainer layout of its own, and an app that
// wanted a find band or a spell underline wrote a fourth out of copied
// constants -- the inset, the line pitch, the vertical centring, the
// left margin -- with nothing to break loudly when one of them changed.
//
// So the layout is a value now. detail::layout_label() resolves the
// face, the size, the wrap, the alignment and every run's place, and
// both renderers draw what it returns; ui::text_rects() and text
// selection read the same lines. There is no second implementation to
// drift, which is the entire point.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../../ecs.h"
#include "../../font_helper.h"
#include "../../logging.h"
#include "../../warn_once.h"
#include "../window_manager.h"
#include "components.h"
#include "context.h"
#include "fmt/format.h"
#include "text_selection.h"
#include "text_unit_motion.h"
#include "theme.h"

namespace afterhours {
namespace ui {

namespace detail {

static inline RectangleType snap_origin(RectangleType rect,
                                        ScalingMode mode, float ui_scale) {
  const float scale = mode == ScalingMode::Adaptive ? ui_scale : 1.0f;
  if (scale <= 0.f)
    return rect;
  rect.x = std::round(rect.x * scale) / scale;
  rect.y = std::round(rect.y * scale) / scale;
  return rect;
}

static inline RectangleType apply_text_offset(RectangleType rect,
                                              TextAlignment alignment,
                                              float dx, float dy) {
  rect.y += dy;
  if (alignment == TextAlignment::Right) {
    rect.width = std::max(0.f, rect.width + dx);
  } else if (alignment == TextAlignment::Center) {
    rect.x += dx;
  } else {
    rect.x += dx;
    rect.width = std::max(0.f, rect.width - dx);
  }
  return rect;
}

static inline const Theme &theme_for(const Entity &entity,
                                     const Theme &fallback) {
  return entity.has<HasThemeSnapshot>()
             ? entity.get<HasThemeSnapshot>().theme
             : fallback;
}

static inline bool is_hidden_for_render(const Entity &entity) {
  const Entity *current = &entity;
  for (int depth = 0; depth < 64; ++depth) {
    if (current->has<ShouldHide>()) return true;
    if (!current->has<UIComponent>()) return false;
    const auto &cmp = current->get<UIComponent>();
    if (cmp.should_hide) return true;
    if (cmp.parent < 0 || cmp.parent == current->id) return false;
    auto parent = UICollectionHolder::getEntityForID(cmp.parent);
    if (!parent) return false;
    current = &parent.asE();
  }
  return false;
}

} // namespace detail

// Auto-fit's floor, matching TypographyScale::MIN_ACCESSIBLE_SIZE_720P.
#ifndef AFTERHOURS_MIN_FONT_SIZE
#define AFTERHOURS_MIN_FONT_SIZE 16.0f
#endif
constexpr float MIN_FONT_SIZE = AFTERHOURS_MIN_FONT_SIZE;

// Auto-fit's floor for a theme: its runtime value when it set one, the
// compile-time constant otherwise, following the zoom only when asked.
inline float resolved_min_font_size(const Theme &theme) {
  const float base = theme.min_font_size > 0.f && std::isfinite(theme.min_font_size)
                         ? theme.min_font_size
                         : MIN_FONT_SIZE;
  if (!theme.min_font_scales_with_ui_scale)
    return base;
  const float zoom = (std::isfinite(theme.ui_scale) && theme.ui_scale > 0.f
                          ? theme.ui_scale
                          : 1.f) *
                     (std::isfinite(theme.text_scale) && theme.text_scale > 0.f
                          ? theme.text_scale
                          : 1.f);
  return base * zoom;
}
inline float resolved_min_font_size() {
  return resolved_min_font_size(imm::ThemeDefaults::get().theme);
}
// Font size threshold for debug visualization - text is likely unreadable
constexpr float DEBUG_FONT_SIZE_THRESHOLD = 8.0f;

// Enable visual debug indicators for text that can't fit in containers
// Define AFTERHOURS_DEBUG_TEXT_OVERFLOW to show red corner indicators
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
constexpr bool SHOW_TEXT_OVERFLOW_DEBUG = true;
#else
constexpr bool SHOW_TEXT_OVERFLOW_DEBUG = false;
#endif

// Result struct for position_text that includes whether text fits properly
// Where a label sits inside its box. Device pixels, so it does not scale.
inline constexpr float kTextInset = 5.f;

// kTextInset, or less on a box too small to spend it.
inline Vector2Type text_inset_for(const RectangleType &rect) {
  if (rect.width <= 0.0f || rect.height <= 0.0f)
    return Vector2Type{0.0f, 0.0f};
  return Vector2Type{std::min(kTextInset, rect.width * 0.4f),
                     std::min(kTextInset, rect.height * 0.4f)};
}

// Padding on a label-only element does nothing. Honouring it would move every
// existing label, so say so instead.
inline void warn_ignored_label_padding(const Entity &entity,
                                      const UIComponent &cmp) {
  if (cmp.padding_is_default || !cmp.children.empty())
    return;
  // Children()-sized labels do use padding: layout adds it to measured text.
  if (cmp.desired[Axis::X].dim == Dim::Children ||
      cmp.desired[Axis::Y].dim == Dim::Children)
    return;
  const float padd = cmp.computed_padd[Axis::X] + cmp.computed_padd[Axis::Y];
  if (padd <= 0.f)
    return;
  // Once per run: wm alone has 541 of these.
  static bool warned = false;
  static int suppressed = 0;
  if (warned) {
    suppressed++;
    return;
  }
  warned = true;
  const std::string name = entity.has<UIComponentDebug>()
                               ? entity.get<UIComponentDebug>().name()
                               : std::string();
  log_warn("'{}' sets padding on a label with no children. That does nothing "
           "Use text_inset for text spacing, margin for external spacing, or "
           "padding on a wrapper. Further cases are not repeated.",
           name.empty() ? "<unnamed>" : name);
  (void)suppressed;
}

struct TextPositionResult {
  RectangleType rect;
  bool text_fits; // false if font was clamped to minimum (text won't fit)
  // The laid-out width before any ellipsis, for the e2e fit probe.
  float text_width = 0.f;
};

static inline TextPositionResult
position_text_ex(const ui::FontManager &fm, const std::string &text,
                 RectangleType container, TextAlignment alignment,
                 Vector2Type margin_px, float explicit_font_size = 0.f,
                 float extra_spacing = 0.f,
                 TextOverflow text_overflow = TextOverflow::Clip,
                 // False for callers that clip on purpose (a text field) or
                 // that are only measuring. The overflow warning means "your
                 // text is being cut off and you may not have noticed"; for
                 // those callers it is neither news nor actionable.
                 bool report_overflow = true,
                 // The row height with_line_height() pinned, or 0 for the
                 // face's own. It decides what the text occupies when the
                 // font size is pinned too, which is the CSS line box a
                 // caller copies from a mock.
                 float line_height_px = 0.f,
                 const TextEffects &effects = {},
                 // Em tracking resolves against each size auto-fit tries,
                 // which is why it travels unresolved.
                 TextAdvance advance = {}) {
  const float font_floor = resolved_min_font_size();
  // Early return for empty text - prevents infinite loop in font size
  // calculation
  if (text.empty()) {
    return TextPositionResult{
        .rect =
            RectangleType{
                .x = container.x + margin_px.x,
                .y = container.y + margin_px.y,
                .width = font_floor,
                .height = font_floor,
            },
        .text_fits = true,
    };
  }

  Font font = fm.get_active_font();

  // Calculate the maximum text size based on the container size and margins
  Vector2Type max_text_size = Vector2Type{
      .x = container.width - 2 * margin_px.x,
      .y = container.height - 2 * margin_px.y,
  };

  // Check for invalid container (negative or zero usable space)
  if (max_text_size.x <= 0 || max_text_size.y <= 0) {
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
    // Only warn when overflow persists across multiple frames. Elements with
    // percent/absolute sizing may have zero dimensions on their first layout
    // frame before the autolayout pass resolves them.
    static std::unordered_map<std::string, int> overflow_frame_count;
    overflow_frame_count[text]++;
    if (overflow_frame_count[text] == 3) {
      log_warn("Container too small for text: container={}x{}, margins={}x{}, "
               "text='{}'",
               container.width, container.height, margin_px.x, margin_px.y,
               text.length() > 20 ? text.substr(0, 20) + "..." : text);
    }
#endif
    return TextPositionResult{
        .rect =
            RectangleType{
                .x = container.x + margin_px.x,
                .y = container.y + margin_px.y,
                .width = font_floor,
                .height = font_floor,
            },
        .text_fits = false,
    };
  }
  // TODO add some caching here?

  float font_size;
  bool text_fits;
  float laid_out_width = 0.f;

  // "Does it fit" has to be asked of the layout the text will actually be
  // drawn as. A wrapping or hard-broken label measured as one long line is
  // always wider than its box, so every one of them reported as overflowing --
  // which is both wrong and loud, since the warning fires per frame per size
  // and a dragged box is a new size every frame.
  const bool measures_as_block = text_overflow == TextOverflow::Wrap ||
                                 text.find('\n') != std::string::npos;
  // `pinned` is set only where the font size is pinned as well. Auto-fit
  // still sizes the font against the face's own line, because a row height
  // on its own says nothing about how large the glyphs in it should be.
  const auto measure_laid_out = [&](float size, bool pinned = false) {
    const float spacing = advance.spacing(size, extra_spacing);
    const auto measured = [&](const std::string &s) {
      Vector2Type v = detail::measure_with_tabular(
          s, advance.tabular_numbers, [&](const std::string &one) {
            return measure_text(font, one.c_str(), size, spacing);
          });
      v.x *= effects.scale_x();
      return v;
    };
    if (!measures_as_block) {
      Vector2Type v = measured(text);
      if (pinned && line_height_px > 0.f)
        v.y = line_height_px;
      return v;
    }
    const auto m = detail::measure_wrapped(text, max_text_size.x, measured);
    return Vector2Type{m.width, pinned && line_height_px > 0.f
                                    ? line_height_px *
                                          static_cast<float>(std::max(1, m.line_count))
                                    : m.height};
  };

  if (explicit_font_size > 0.f) {
    // Exact-size mode: use the requested size directly (never downscale to fit).
    // Text may overflow; report that accurately via text_fits so the overflow
    // debug indicator + warning cover explicitly-sized text too (previously
    // hardcoded true, so an oversized explicit font silently clipped).
    // Report it, do not only resize it silently.
    if (const float warn_at =
            imm::ThemeDefaults::get().theme.min_font_size_warn_720p;
        warn_at > 0.f && explicit_font_size < warn_at) {
      warn_once(static_cast<int>(explicit_font_size * 100.f),
                "text asks for {}px, below this app's {}px readability floor",
                explicit_font_size, warn_at);
    }
    font_size = explicit_font_size;
    if (std::getenv("AH_TRACE_LBL") && !text.empty())
      log_warn("LBL '{}' fs={} box={}x{}", text.substr(0, 14), font_size,
               container.width, container.height);
    Vector2Type ts = measure_laid_out(font_size, true);
    laid_out_width = ts.x;
    // Height is judged against the box, not the box less the inset. The
    // inset cancels out of the centring below and the label is scissored to
    // its box, so charging it called an exactly-sized box clipped when
    // nothing was going to clip it. Auto-fit still reserves the inset,
    // because there the inset is what the font is being sized to leave.
    // Half a pixel, as the line-drawing loop allows: a pinned 30px row
    // twice over is a 60px box, whatever float rounding says.
    text_fits = ts.y <= container.height + 0.5f &&
                (text_overflow == TextOverflow::Ellipsis ||
                 ts.x <= max_text_size.x + 0.5f);
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
    if (!text_fits && report_overflow) {
      // Keyed on the LAYOUT, not the string. Keying on text meant an editable
      // field logged a fresh line on every keystroke -- and grew this set
      // without bound for the life of the process. The container and font are
      // the actionable part anyway; the string is only there to locate it.
      //
      // Quantised, because a container being *dragged* is a new exact size
      // every frame, which brings back both the per-frame spam and the
      // unbounded set. A resize crosses a 25px bucket rarely enough to stay
      // readable while still reporting each distinct size it settles at. The
      // cap is the backstop for anything that defeats the bucketing.
      constexpr int kBucket = 25;
      constexpr size_t kMaxLogged = 64;
      static std::unordered_set<std::string> logged_explicit;
      const std::string key =
          fmt::format("{}x{}@{}", (int)container.width / kBucket,
                      (int)container.height / kBucket, (int)font_size);
      if (logged_explicit.size() < kMaxLogged &&
          logged_explicit.insert(key).second) {
        // Name the API: with_wrap() is flex wrap and does nothing here, and
        // that is the first thing people reach for.
        log_warn("Text '{}' at explicit font {} overflows container {}x{} "
                 "(margins {}x{}) - it will be clipped, not downscaled. To "
                 "wrap it use with_text_overflow(TextOverflow::Wrap); "
                 "with_wrap() is flex wrap and will not help",
                 text.length() > 20 ? text.substr(0, 20) + "..." : text,
                 font_size, container.width, container.height, margin_px.x,
                 margin_px.y);
        if (logged_explicit.size() == kMaxLogged)
          log_warn("... further text-overflow warnings suppressed");
      }
    }
#endif
  } else {
    // Use binary search to find largest font size that fits
    float low = font_floor;
    float high = std::min(max_text_size.y, 200.f); // Cap at reasonable max
    font_size = low;

    // When text_overflow is Ellipsis, text will be truncated to fit width,
    // so only constrain font size by height.
    const bool width_constrained = (text_overflow != TextOverflow::Ellipsis);

    while (high - low > 0.5f) {
      float mid = (low + high) / 2.f;
      Vector2Type ts = measure_laid_out(mid);
      bool fits = ts.y <= max_text_size.y &&
                  (!width_constrained || ts.x <= max_text_size.x);
      if (fits) {
        font_size = mid;
        low = mid;
      } else {
        high = mid;
      }
    }

    // The search starts at the floor and only ever raises, so asking whether
    // font_size landed below it is always false. Measure instead.
    const Vector2Type fitted = measure_laid_out(font_size);
    laid_out_width = fitted.x;
    text_fits = fitted.y <= max_text_size.y &&
                (!width_constrained || fitted.x <= max_text_size.x);
    if (!text_fits) {
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
      // Only log once per unique text to avoid spamming
      static std::unordered_set<std::string> logged_texts;
      if (logged_texts.find(text) == logged_texts.end()) {
        logged_texts.insert(text);
        log_warn("Text '{}' cannot fit in container {}x{} with margins {}x{} "
                 "even at the {} floor - it will be clipped",
                 text.length() > 20 ? text.substr(0, 20) + "..." : text,
                 container.width, container.height, margin_px.x, margin_px.y,
                 font_floor);
      }
#endif
    }
  }

  // Measure with final font size for accurate positioning. The height
  // stays the face's own even under a pinned row: glyphs centre in the box
  // by where they actually are, while the row says what they occupy.
  Vector2Type text_size = detail::measure_with_tabular(
      text, advance.tabular_numbers, [&](const std::string &one) {
        return measure_text(font, one.c_str(), font_size,
                            advance.spacing(font_size, extra_spacing));
      });
  text_size.x *= effects.scale_x();

  // Calculate the text position based on the alignment and margins
  Vector2Type position;
  switch (alignment) {
  default:
    log_warn("Unknown alignment: {}", static_cast<int>(alignment));
    [[fallthrough]];
  case TextAlignment::None: // None defaults to Left alignment
  case TextAlignment::Left:
    position = Vector2Type{
        // No first-glyph bearing: every backend's text draw already puts
        // the glyph at its own offset inside the advance, so adding it
        // here counted it twice -- and only on raylib, where the other
        // renderer didn't, which moved left-aligned labels by a bearing
        // when an app flipped use_batched.
        .x = container.x + margin_px.x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  case TextAlignment::Center: {
    // Calculate centered position, but clamp to prevent starting before
    // container left edge
    float centered_offset =
        (container.width - 2 * margin_px.x - text_size.x) / 2;
    float text_x = container.x + margin_px.x + centered_offset;
    // Clamp so text never starts before container left edge
    text_x = std::max(container.x + margin_px.x, text_x);
    position = Vector2Type{
        .x = text_x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  }
  case TextAlignment::Right:
    position = Vector2Type{
        .x = container.x + container.width - margin_px.x - text_size.x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  }

  return TextPositionResult{
      .rect =
          RectangleType{
              .x = position.x,
              .y = position.y,
              .width = font_size,
              .height = font_size,
          },
      .text_fits = text_fits,
      .text_width = laid_out_width,
  };
}

// Backwards-compatible wrapper that returns just the rectangle
static inline RectangleType position_text(const ui::FontManager &fm,
                                          const std::string &text,
                                          RectangleType container,
                                          TextAlignment alignment,
                                          Vector2Type margin_px) {
  return position_text_ex(fm, text, container, alignment, margin_px).rect;
}

// Space reserved between a label and its own box, per side. A widget's own
// override wins over the theme, and the result scales with ui_scale -- held as
// a device-pixel constant it slid every label toward its leading edge as the
// app zoomed in.
//
// Takes the theme rather than reaching for ThemeDefaults, because a screen is
// free to assign context.theme a whole preset and that is what the colour and
// focus-ring paths read. Resolving the inset from the other struct would let
// one label take its colour from one theme and its geometry from another.
static inline Vector2Type
resolve_text_inset(const Theme &theme,
                   const std::optional<Vector2Type> &override_ = std::nullopt) {
  const Vector2Type base = override_.value_or(theme.text_inset);
  return Vector2Type{base.x * theme.ui_scale, base.y * theme.ui_scale};
}

namespace detail {

// The pinned row height in pixels, or 0. One copy, because the two
// renderers and resolved_text_origin all have to agree about it.
inline float resolved_line_height(const HasLabel &label, const UIComponent &cmp,
                                  float screen_height,
                                  float visual_scale = 1.f) {
  if (!label.line_height.has_value())
    return 0.f;
  const auto &theme = imm::ThemeDefaults::get().theme;
  // The row follows the visual scale with the glyphs.
  return resolve_font_size(*label.line_height, screen_height,
                           cmp.resolved_scaling_mode, theme.ui_scale,
                           theme.text_scale) *
         visual_scale;
}

// A run's effects, with the gradient cut to the part of the line that run
// occupies. Handing every run the whole gradient would restart it at each
// colour change, which is the one thing a gradient across a word mustn't do.
inline TextEffects effects_for_part(TextEffects effects, float begin,
                                    float end, float total) {
  if (effects.has_gradient() && total > 0.f)
    effects.gradient = effects.gradient->slice(begin / total, end / total);
  return effects;
}

} // namespace detail

// For the free draw helpers, which are not handed a context. ThemeDefaults is
// what context.theme is seeded from each frame, so this agrees with the entity
// path for every screen that does not swap its theme.
static inline Vector2Type default_text_inset() {
  return resolve_text_inset(imm::ThemeDefaults::get().theme);
}


namespace detail {

// The backend's own numbers for text_run_geometry. The line's baseline
// comes from the label's face, not the run's, so a bold superscript and a
// regular one sit on the same raised baseline.
inline TextRunGeometry run_geometry_for(Font base, Font face,
                                        const TextSpan &run, float font_size,
                                        float line_height, float spacing,
                                        float run_spacing) {
  const float run_size = text_span_font_size(run, font_size);
  const auto height = [](Font f, float size, float at_spacing) {
    const float h = measure_text(f, "Ag", size, at_spacing).y;
    return h > 0.f ? h : size;
  };
  return text_run_geometry(
      run, font_size, line_height, height(base, font_size, spacing),
      text_ascent(base, font_size), height(face, run_size, run_spacing),
      text_ascent(face, run_size));
}

// How tall each line stacks. A pinned row height wins outright, because
// fixed rows are why a caller pins one.
template <typename GeometryFn>
inline std::vector<TextLineMetrics>
lines_metrics_for(const std::vector<TextRunLine> &lines, float line_height,
                  bool pinned, GeometryFn &&geometry) {
  return pinned ? uniform_text_lines_metrics(lines.size(), line_height)
                : text_lines_metrics(lines, line_height, geometry);
}

// A run's share of its line: up to the next run, or to the end. Adjacent
// advances meet, so a highlight or rule has no stripe of page in it.
inline float run_advance(const std::vector<float> &offsets, size_t i,
                         float line_width) {
  return (i + 1 < offsets.size() ? offsets[i + 1] : line_width) - offsets[i];
}

// One run colour at the widget's opacity. The band, glyphs and rules go
// together, which a styled label used to skip entirely.
inline Color run_paint(Color color, float opacity) {
  return opacity < 1.f ? colors::opacity_pct(color, opacity) : color;
}

// One run as it will actually paint: the face resolved for its weight,
// the box its advance occupies, where its glyphs start inside that box,
// and which source bytes it stands for. An ellipsised run's text runs on
// past its source range by the three dots, which belong to no byte.
struct LaidOutRun {
  const TextSpan *span = nullptr;
  std::string_view text;
  Color color{};
  std::string font_name;
  size_t begin = 0;
  size_t end = 0;
  RectangleType rect{};
  Vector2Type glyph{};
  float measured_height = 0.f;
  // The run's own size and spacing: em tracking follows a script down,
  // a pixel amount stays pixels. `advance` is its share of the line,
  // which can differ from rect.width by the spacing at a join.
  float font_size = 0.f;
  float spacing = 1.f;
  float advance = 0.f;
  std::optional<RectangleType> background;
  Color background_color{};
  std::vector<RectangleType> rules;
  Color decoration_color{};
  TextEffects effects;

  [[nodiscard]] bool object() const { return span && span->object; }
};

// One visual line. `rect` is the line box the alignment chose -- its
// width is the joined measurement wrapped and aligned as one string,
// which can sit a spacing or two past the last run's own advance.
// A line that partly fits still draws and the own-box scissor clips it,
// so its bytes keep their rects. `drawn` is false only when the line's
// top is past the box -- nobody can see those bytes, and a range that
// only touches one has no rect.
struct LaidOutLine {
  size_t begin = 0;
  size_t end = 0;
  RectangleType rect{};
  std::vector<LaidOutRun> runs;
  bool drawn = true;
};

struct LabelLayoutRequest {
  const std::string *text = nullptr;
  const std::vector<TextSpan> *spans = nullptr;
  RectangleType rect{};
  TextAlignment alignment = TextAlignment::Left;
  TextOverflow overflow = TextOverflow::Clip;
  Vector2Type inset{};
  float explicit_font_size = 0.f;
  float letter_spacing = 0.f;
  TextAdvance advance;
  float line_height_px = 0.f;
  TextEffects effects;
  // The family a run's weight resolves against, and the weight a run
  // that asks for none inherits.
  std::string base_font;
  colors::FontWeight component_weight = colors::FontWeight::Regular;
  Color plain_color{};
  // Styled runs only; plain_color arrives already faded by its caller.
  float run_opacity = 1.f;
  bool report_overflow = true;
};

// A label laid out in the screen space of the box it was handed. The
// wrapped lines point into the wrap memo and a plain single line points
// into the caller's string, so asking every frame does not copy the text;
// that also means a layout is for the frame that asked, not a thing to
// keep.
struct LabelLayout {
  FontManager *fonts = nullptr;
  std::string source_storage;
  bool source_owned = false;
  std::string_view source;
  std::vector<TextSpan> display_storage;
  const WrappedRuns *wrapped = nullptr;
  RectangleType box{};
  Vector2Type inset{};
  float font_size = 0.f;
  float line_height = 0.f;
  float spacing = 1.f;
  TextAdvance advance;
  float horizontal_scale = 1.f;
  TextAlignment alignment = TextAlignment::Left;
  std::string component_face;
  bool block = false;
  bool text_fits = true;
  bool truncated = false;
  TextPositionResult positioned{{}, true};
  std::vector<LaidOutLine> lines;

  LabelLayout() = default;
  LabelLayout(const LabelLayout &) = delete;
  LabelLayout &operator=(const LabelLayout &) = delete;
  LabelLayout(LabelLayout &&other) noexcept
      : fonts(other.fonts),
        source_storage(std::move(other.source_storage)),
        source_owned(other.source_owned), source(other.source),
        display_storage(std::move(other.display_storage)),
        wrapped(other.wrapped), box(other.box), inset(other.inset),
        font_size(other.font_size), line_height(other.line_height),
        spacing(other.spacing), advance(other.advance),
        horizontal_scale(other.horizontal_scale),
        alignment(other.alignment),
        component_face(std::move(other.component_face)), block(other.block),
        text_fits(other.text_fits), truncated(other.truncated),
        positioned(other.positioned), lines(std::move(other.lines)) {
    // A short string moves its bytes with it, so the view has to follow.
    if (source_owned)
      source = source_storage;
  }
  LabelLayout &operator=(LabelLayout &&) = delete;

  // Where a byte boundary sits on its line, measured inside the run that
  // painted it. Measuring the joined line instead would put the answer a
  // letter spacing away from the glyphs at every colour boundary,
  // because the runs really are drawn one call each.
  [[nodiscard]] float x_at(const LaidOutLine &line, size_t byte) const {
    const LaidOutRun *last = nullptr;
    for (const LaidOutRun &run : line.runs) {
      if (run.end <= run.begin)
        continue;
      if (byte <= run.begin && !last)
        return run.rect.x;
      last = &run;
      if (byte > run.end)
        continue;
      if (run.object())
        return byte <= run.begin ? run.rect.x : run.rect.x + run.rect.width;
      const std::string prefix(run.text.substr(0, byte - run.begin));
      return run.rect.x +
             measure_with_tabular(
                 prefix, advance.tabular_numbers,
                 [&](const std::string &one) {
                   return measure_text(fonts->get_font(run.font_name),
                                       one.c_str(), run.font_size,
                                       run.spacing);
                 })
                     .x *
                 horizontal_scale;
    }
    if (!last)
      return line.rect.x;
    return x_at(line, last->end);
  }

  // Screen rects for a source byte range, one a line it touches. The
  // rules text_rects() documents all live here, so selection painting
  // cannot answer a boundary case differently from the public call.
  [[nodiscard]] std::vector<RectangleType> rects_for(size_t begin,
                                                      size_t end) const {
    std::vector<RectangleType> out;
    if (begin >= end || source.empty())
      return out;
    begin = std::min(begin, source.size());
    end = std::min(end, source.size());
    if (begin >= end)
      return out;
    // A range that starts or ends inside a grapheme takes the whole
    // grapheme. Half a glyph has no rect, and quietly dropping it would
    // make a search for the bytes a caller really holds come back empty.
    for (size_t i = 0; i < source.size();) {
      const size_t next = next_grapheme_end(source, i);
      if (i < begin && begin < next)
        begin = i;
      if (i < end && end < next)
        end = next;
      i = next;
    }
    for (const LaidOutLine &line : lines) {
      if (!line.drawn)
        continue;
      const size_t from = std::max(begin, line.begin);
      const size_t to = std::min(end, line.end);
      if (from >= to)
        continue;
      const float x0 = x_at(line, from);
      const float x1 = x_at(line, to);
      out.push_back(RectangleType{x0, line.rect.y, std::max(0.f, x1 - x0),
                                  line.rect.height});
    }
    return out;
  }

  // Which byte a point lands on, for a drag. Above the first drawn line
  // and below the last clamp to those lines, which is what a drag that
  // runs off the block should do; a dropped or ellipsised byte is not
  // reachable, because nobody can see it to aim at it.
  [[nodiscard]] size_t byte_offset_at(Vector2Type point) const {
    const LaidOutLine *chosen = nullptr;
    for (const LaidOutLine &line : lines) {
      if (!line.drawn)
        continue;
      chosen = &line;
      if (point.y < line.rect.y + line.rect.height)
        break;
    }
    if (!chosen)
      return 0;
    size_t best = chosen->begin;
    float best_dist = std::abs(point.x - x_at(*chosen, best));
    const auto consider = [&](size_t byte) {
      const float dist = std::abs(point.x - x_at(*chosen, byte));
      if (dist < best_dist) {
        best_dist = dist;
        best = byte;
      }
    };
    for (size_t i = chosen->begin; i < chosen->end;) {
      i = std::min(chosen->end, next_grapheme_end(source, i));
      consider(i);
    }
    return best;
  }
};

static inline LabelLayout layout_label(FontManager &fonts,
                                       const LabelLayoutRequest &req) {
  LabelLayout out;
  out.fonts = &fonts;
  out.box = req.rect;
  out.inset = req.inset;
  out.alignment = req.alignment;
  out.advance = req.advance;
  out.horizontal_scale = req.effects.scale_x();

  const bool styled = req.spans && !req.spans->empty();
  size_t spans_bytes = 0;
  if (styled)
    for (const TextSpan &span : *req.spans)
      spans_bytes += span.text.size();
  if (styled && (!req.text || req.text->size() != spans_bytes)) {
    for (const TextSpan &span : *req.spans)
      out.source_storage += span.text;
    out.source_owned = true;
    out.source = out.source_storage;
  } else if (req.text) {
    out.source = *req.text;
  }
  const std::string empty;
  const std::string &source_string =
      out.source_owned ? out.source_storage : (req.text ? *req.text : empty);

  // A run that asks for a family, weight or slant gets it; one that
  // doesn't inherits the component's. Resolving against the active face
  // instead made a bold component swallow every span weight under it, and
  // made an unset font mean whichever widget drew last. A base that names
  // one family face ("sans@700i") still says what the component is when
  // the component weight doesn't, so bold inside an italic label leans.
  colors::FontWeight inherited_weight = req.component_weight;
  bool inherited_italic = false;
  if (const auto base_face = fonts.face_named(req.base_font)) {
    inherited_italic = base_face->italic;
    if (inherited_weight == colors::FontWeight::Regular)
      inherited_weight = static_cast<colors::FontWeight>(base_face->weight);
  }
  struct FaceRequest {
    std::string face;
    colors::FontWeight weight;
    bool italic;
    std::string name;
  };
  std::vector<FaceRequest> faces;
  const auto font_for = [&](const TextSpan &span) {
    for (const FaceRequest &seen : faces)
      if (seen.face == span.face && seen.weight == span.weight &&
          seen.italic == span.italic)
        return seen.name;
    const std::string name = font_name_for_span(
        fonts, req.base_font, span, inherited_weight, inherited_italic);
    faces.push_back({span.face, span.weight, span.italic, name});
    return name;
  };
  const TextSpan plain_span{"", req.plain_color};
  const std::string component_face = font_for(plain_span);
  out.component_face = component_face;

  // position_text_ex measures with the active face, so that face has to
  // be this label's for the length of the question and the caller's
  // again afterwards.
  const std::string previous_active = fonts.active_font;
  fonts.active_font = component_face;
  out.positioned = position_text_ex(
      fonts, source_string, req.rect, req.alignment, req.inset,
      req.explicit_font_size, req.letter_spacing, req.overflow,
      req.report_overflow, req.line_height_px, req.effects, req.advance);
  fonts.active_font = previous_active;
  out.text_fits = out.positioned.text_fits;
  out.font_size = req.explicit_font_size > 0.f ? req.explicit_font_size
                                                : out.positioned.rect.height;
  out.spacing = req.advance.spacing(out.font_size, req.letter_spacing);
  if (out.source.empty() || out.font_size < 1.f) {
    out.truncated = !out.source.empty();
    out.line_height = req.line_height_px > 0.f ? req.line_height_px
                                                : out.font_size;
    return out;
  }

  const auto weighted_width = [&](const std::string &text,
                                  const TextSpan &span) {
    // A run's digits take that run's face's cell, at that run's size.
    const float run_size = text_span_font_size(span, out.font_size);
    const float run_spacing =
        req.advance.spacing(run_size, req.letter_spacing);
    return measure_with_tabular(
               text, out.advance.tabular_numbers,
               [&](const std::string &one) {
                 return measure_text(fonts.get_font(font_for(span)),
                                     one.c_str(), run_size, run_spacing);
               })
               .x *
           out.horizontal_scale;
  };
  const float avail_width = req.rect.width - 2.f * req.inset.x;
  const bool hard_breaks = out.source.find('\n') != std::string_view::npos;
  const bool wants_wrap = req.overflow == TextOverflow::Wrap &&
                          req.explicit_font_size > 0.f && avail_width > 0.f;
  // Ellipsis truncates a single line. Text with hard breaks keeps its
  // lines and clips them, which is what the immediate path always did;
  // ellipsising the joined string first would let one long first line
  // swallow every line after it.
  const bool ellipsize = req.overflow == TextOverflow::Ellipsis &&
                         avail_width > 0.f && !hard_breaks;
  size_t keep = out.source.size();
  bool cut = false;

  const std::vector<TextSpan> *display = styled ? req.spans : nullptr;
  if (styled && ellipsize) {
    EllipsizedRuns shown =
        ellipsize_runs_ex(*req.spans, avail_width, weighted_width, out.font_size);
    keep = shown.keep;
    cut = shown.truncated;
    out.display_storage = std::move(shown.runs);
    display = &out.display_storage;
  }

  // A wrapping label may still turn out to fit on one line, and then it
  // is a single line with a single line's centring. Only the wrap can
  // say, so the block below demotes it when the wrap answers one.
  out.block = styled || hard_breaks || wants_wrap;

  if (out.block) {
    const float wrap_width = wants_wrap ? avail_width : 1e9f;
    // Every face a run resolved to belongs in the key beside the family.
    // A bold component and a regular one break the same spans in
    // different places, and so does a bold variant that finished loading
    // after the first frame; the old key served both the earlier lines.
    std::string key_font = req.base_font + "|" + component_face;
    if (display)
      for (const TextSpan &span : *display) {
        const std::string face = font_for(span);
        if (key_font.find("|" + face) == std::string::npos)
          key_font += "|" + face;
      }
    const std::uint64_t key =
        display ? wrap_memo::key_for(*display, wrap_width, out.font_size,
                                     out.spacing, key_font,
                                     out.horizontal_scale, out.advance)
                : wrap_memo::key_for_text(out.source, req.plain_color,
                                          wrap_width, out.font_size,
                                          out.spacing, key_font,
                                          out.horizontal_scale,
                                          out.advance);
    out.wrapped = wrap_memo::lookup(key);
    if (!out.wrapped) {
      if (!display) {
        out.display_storage = {TextSpan{std::string(out.source), req.plain_color}};
        display = &out.display_storage;
      }
      out.wrapped = &wrap_memo::store(
          key, wrap_runs_to_width_ex(*display, wrap_width, weighted_width,
                                     out.font_size));
    }
    if (!styled && !hard_breaks && out.wrapped->lines.size() <= 1) {
      out.block = false;
      out.wrapped = nullptr;
      out.display_storage.clear();
    }
  }

  out.line_height =
      req.line_height_px > 0.f
          ? req.line_height_px
          : measure_text(fonts.get_font(component_face), "Ag", out.font_size,
                         out.spacing)
                .y;
  if (out.line_height <= 0.f)
    out.line_height = out.font_size;

  const auto align_x = [&](float line_width) {
    const float left = req.rect.x + req.inset.x;
    if (req.alignment == TextAlignment::Center)
      return std::max(left, left + (avail_width - line_width) * 0.5f);
    if (req.alignment == TextAlignment::Right)
      // No clamp: an over-wide right-aligned line keeps its right edge
      // and overflows to the left, so the own-box clip shows its end.
      // That is position_text_ex's answer, and the batched executor's
      // clamp was the copy that drifted.
      return left + avail_width - line_width;
    return left;
  };

  if (!out.block) {
    std::string_view shown = out.source;
    if (ellipsize) {
      std::string text = ellipsize_text(
          out.source, avail_width, [&](const std::string &s) {
            return weighted_width(s, plain_span);
          });
      if (text != out.source) {
        cut = true;
        keep = text.size() >= 3 ? text.size() - 3 : 0;
        out.display_storage = {TextSpan{std::move(text), req.plain_color}};
        shown = out.display_storage.front().text;
      }
    }
    const float width =
        measure_with_tabular(
            std::string(shown), out.advance.tabular_numbers,
            [&](const std::string &one) {
              return measure_text(fonts.get_font(component_face), one.c_str(),
                                  out.font_size, out.spacing);
            })
                .x *
            out.horizontal_scale;
    const float y = req.rect.y +
                    std::max(0.f, (req.rect.height - out.line_height) * 0.5f);
    LaidOutLine line;
    line.begin = 0;
    line.end = keep;
    line.rect = {align_x(width), y, width, out.line_height};
    LaidOutRun run;
    run.span = out.display_storage.empty() ? nullptr : &out.display_storage.front();
    run.text = shown;
    run.color = req.plain_color;
    run.font_name = component_face;
    run.begin = 0;
    run.end = keep;
    run.rect = line.rect;
    run.measured_height =
        measure_text(fonts.get_font(component_face), "Ag", out.font_size,
                     out.spacing)
            .y;
    // The glyphs centre in the box, not in a pinned row taller than it.
    run.glyph = {line.rect.x,
                 req.rect.y +
                     (req.rect.height - run.measured_height) * 0.5f};
    run.font_size = out.font_size;
    run.spacing = out.spacing;
    run.advance = width;
    run.effects = req.effects;
    line.runs.push_back(std::move(run));
    out.lines.push_back(std::move(line));
    out.truncated = cut || !out.text_fits;
    return out;
  }

  const auto geometry_for = [&](const TextSpan &span) {
    const float run_size = text_span_font_size(span, out.font_size);
    return run_geometry_for(
        fonts.get_font(component_face), fonts.get_font(font_for(span)), span,
        out.font_size, out.line_height, out.spacing,
        req.advance.spacing(run_size, req.letter_spacing));
  };
  const auto metrics_for = [&] {
    return lines_metrics_for(out.wrapped->lines, out.line_height,
                             req.line_height_px > 0.f, geometry_for);
  };
  std::vector<TextLineMetrics> metrics = metrics_for();
  // Auto-fit sized the font against the block it measured, but a styled
  // block can still come out taller once real runs measure it, so an
  // unpinned size shrinks to fit every line at the height each needs. A
  // pinned row height is the caller's row and is never shrunk.
  if (req.line_height_px <= 0.f && req.explicit_font_size <= 0.f &&
      out.wrapped->lines.size() > 1 && req.rect.height > 0.f) {
    const float want = text_lines_height(metrics);
    if (want > req.rect.height) {
      out.font_size *= req.rect.height / want;
      out.spacing = req.advance.spacing(out.font_size, req.letter_spacing);
      out.line_height =
          measure_text(fonts.get_font(component_face), "Ag", out.font_size,
                       out.spacing)
              .y;
      if (out.line_height <= 0.f)
        out.line_height = out.font_size;
      metrics = metrics_for();
    }
  }

  const float total = text_lines_height(metrics);
  float y = req.rect.y + std::max(0.f, (req.rect.height - total) * 0.5f);
  bool clipped = false;
  for (size_t i = 0; i < out.wrapped->lines.size(); ++i) {
    const TextRunLine &spans = out.wrapped->lines[i];
    const WrappedLine &range = out.wrapped->ranges[i];
    const float line_top = y;
    y += metrics[i].height;
    LaidOutLine line;
    line.begin = std::min(range.begin, keep);
    line.end = std::min(range.end, keep);
    // One rule for both renderers, selection and text_rects: dropping a
    // line that partly fits emptied any label sized tighter than its face.
    // The height judged is this line's own, so a big run is judged whole.
    line.drawn = line_top < req.rect.y + req.rect.height;
    clipped = clipped ||
              line_top + metrics[i].height >
                  req.rect.y + req.rect.height + 0.5f;
    float line_width = 0.f;
    const std::vector<float> offsets =
        text_run_offsets(spans, weighted_width, line_width, out.font_size);
    line.rect = {align_x(line_width), line_top, line_width, metrics[i].height};
    // Where the nominal line begins inside the grown one. Every run's
    // geometry was computed against it, so nothing below has to know the
    // line grew, and a normal run's offset stays exactly zero.
    const float content_y = line_top + metrics[i].content_y_offset;
    size_t display_at = range.begin;
    for (size_t j = 0; j < spans.size(); ++j) {
      const TextSpan &span = spans[j];
      const TextRunGeometry geom = geometry_for(span);
      const float width =
          span.object ? span.object->width_em * out.font_size
                      : weighted_width(span.text, span);
      LaidOutRun run;
      run.span = &span;
      run.text = span.text;
      // Plain text that took the block path carries plain_color in its
      // span, already faded; only styled runs fade here.
      run.color = styled ? run_paint(span.color, req.run_opacity) : span.color;
      run.font_name = font_for(span);
      run.begin = std::min(display_at, keep);
      run.end = std::min(display_at + span.text.size(), keep);
      run.rect = {line.rect.x + offsets[j], content_y, width, out.line_height};
      run.font_size = geom.font_size;
      run.spacing = req.advance.spacing(run.font_size, req.letter_spacing);
      run.advance = run_advance(offsets, j, line_width);
      run.measured_height =
          measure_text(fonts.get_font(run.font_name), "Ag", run.font_size,
                       run.spacing)
              .y;
      if (run.measured_height <= 0.f)
        run.measured_height = run.font_size;
      // The draw path centres glyphs in the rect the geometry shifted, so
      // this is that rect's glyph top rather than a second derivation. A
      // run on the line keeps the old answer exactly.
      run.glyph = {run.rect.x,
                   content_y + geom.rect_y_offset +
                       (out.line_height - run.measured_height) * 0.5f};
      if (span.background_color) {
        run.background = text_run_background(span, run.rect.x, content_y,
                                             run.advance, geom);
        run.background_color =
            run_paint(*span.background_color, req.run_opacity);
      }
      run.rules =
          text_run_rules(span, run.rect.x, content_y, run.advance, geom);
      run.decoration_color = run_paint(
          span.decoration_color.value_or(span.color), req.run_opacity);
      run.effects =
          effects_for_part(req.effects, offsets[j], offsets[j] + width,
                           line_width);
      line.runs.push_back(std::move(run));
      display_at += span.text.size();
    }
    out.lines.push_back(std::move(line));
  }
  out.truncated = cut || clipped || !out.text_fits;
  return out;
}

// A stated disabled colour first, then explicit, auto-contrast and theme,
// with the disabled look applied once.
inline Color resolve_label_color(const HasLabel &hasLabel, const Theme &theme) {
  if (hasLabel.is_disabled && hasLabel.disabled_text_color.has_value())
    return hasLabel.disabled_text_color.value();
  const Color color = hasLabel.explicit_text_color.has_value()
                          ? hasLabel.explicit_text_color.value()
                      : hasLabel.background_hint.has_value()
                          ? colors::auto_text_color(
                                hasLabel.background_hint.value(), theme.font,
                                theme.darkfont)
                          : theme.font;
  return hasLabel.is_disabled ? theme.disabled_text_variant(color) : color;
}

// The box a widget's text is laid out in: where its ancestors, scroll
// and modifiers put it on screen, with the caller's text offset applied.
// Rotation rides along separately, because an axis-aligned rect cannot
// say where rotated glyphs are and the public call would rather say
// nothing than lie.
struct LabelScreenBox {
  RectangleType draw_rect{};
  float rotation = 0.f;
  Vector2Type rot_center{};
  // Set when draw_rect is layout space and this matrix carries it. The
  // glyphs then stay unscaled in the layout, because the matrix already
  // holds the scale; modifier_scale is the rect path's half of that rule.
  std::optional<Transform2D> matrix;
};

static inline LabelScreenBox label_screen_box(const Entity &entity,
                                              const UIComponent &cmp,
                                              float ui_scale) {
  if (const auto matrix = resolve_matrix_transform(entity))
    return {cmp.rect(), 0.f, rect_center_of(cmp.rect()), matrix};
  RectangleType rect =
      snap_origin(cmp.rect(), cmp.resolved_scaling_mode, ui_scale);
  if (entity.has<HasUIModifiers>())
    rect = entity.get<HasUIModifiers>().apply_modifier(rect);
  const WorldTransform world = resolve_world_transform(entity, rect);
  return {world.rect, world.rotation, world.rot_center, std::nullopt};
}

// An entity's label, resolved the way the renderers resolve it: the
// pinned size with the global text scale, the theme snapshot's inset,
// the component's family and weight.
static inline LabelLayout layout_entity_label(const Entity &entity,
                                              FontManager &fonts,
                                              const Theme &theme,
                                              float screen_height,
                                              RectangleType draw_rect,
                                              Color plain_color,
                                              const TextEffects &effects,
                                              bool report_overflow,
                                              float run_opacity = 1.f) {
  const HasLabel &label = entity.get<HasLabel>();
  const UIComponent &cmp = entity.get<UIComponent>();
  // Pinned type follows the box's visual scale, ancestors included, or a
  // scaled card grows and leaves its text behind. This is the one place
  // that resolves an entity's type, so selection and text_rects agree
  // with the glyphs without either re-deriving it.
  const float visual_scale =
      resolve_matrix_transform(entity) ? 1.f : modifier_scale(entity);
  float explicit_fs = 0.f;
  if (cmp.font_size_explicitly_set) {
    const auto &globals = imm::ThemeDefaults::get().theme;
    float screen_width = -1.f;
    if (auto *res = EntityHelper::get_singleton_cmp<
            window_manager::ProvidesCurrentResolution>())
      screen_width = static_cast<float>(res->current_resolution.width);
    explicit_fs = resolve_font_size(cmp.font_size, screen_height,
                                    cmp.resolved_scaling_mode, globals.ui_scale,
                                    globals.text_scale, screen_height,
                                    screen_width) *
                  visual_scale;
  }
  LabelLayoutRequest req;
  req.text = &label.label;
  req.spans = label.spans.empty() ? nullptr : &label.spans;
  req.rect = apply_text_offset(draw_rect, label.alignment,
                               label.text_x_offset, label.text_y_offset);
  req.alignment = label.alignment;
  req.overflow = label.text_overflow;
  req.inset = resolve_text_inset(theme_for(entity, theme), label.text_inset);
  req.explicit_font_size = explicit_fs;
  req.letter_spacing = label.letter_spacing;
  req.advance = label.advance;
  req.line_height_px =
      resolved_line_height(label, cmp, screen_height, visual_scale);
  req.effects = effects;
  req.base_font = cmp.font_name;
  req.component_weight = cmp.font_weight;
  req.plain_color = plain_color;
  req.report_overflow = report_overflow;
  req.run_opacity = run_opacity;
  return layout_label(fonts, req);
}

} // namespace detail

/// Where a byte range of a label landed on screen: one rect a visual
/// line it touches, each a line box tall, in the same screen space the
/// renderers paint in -- ancestors, scroll, modifiers, text offset,
/// inset, alignment, letter spacing, pinned line height, styled weights
/// and the wrap all accounted for, because this reads the layout the
/// renderers draw rather than reproducing it.
///
/// Offsets index `HasLabel::label`, which for a styled label is its runs
/// joined and for a text field is the display text in the field, masked
/// or placeholder included. The boundary rules:
///
///   - An empty or reversed range is empty, and so is a range entirely
///     past the end. A range that runs past either end clamps.
///   - A boundary inside a grapheme takes the whole grapheme, so a range
///     over part of a multi-byte glyph or an inline object still answers
///     with that glyph's box.
///   - Soft and hard breaks contribute no rect of their own. A phrase
///     split across a wrap answers with a rect on each line, and the
///     space the break consumed is in neither.
///   - Bytes nobody can see have no rect: what an ellipsis cut, and
///     lines whose top is past the box. A line the scissor merely shaves
///     still answers, because it still draws. The dots belong to
///     no byte, so a band stops where the real text does.
///   - The rects are layout geometry, not pixels that survived a
///     scissor. An over-wide clipped line answers past its box and a
///     scrolled row answers where it is; intersect with a clip rect if
///     that's the question you're asking.
///
/// Empty, rather than plausible and wrong, for anything this layout
/// doesn't describe: no label, a checkbox mark drawn instead of one,
/// per-unit text motion (the batched path animates those glyphs away
/// from rest), a drag preview, rotation anywhere up the chain, a hidden
/// widget, and one layout hasn't sized yet. Tooltips and a text area's
/// whole document don't go through the label path at all -- a text area
/// answers per line div, which is what it renders.
///
/// Ask after layout. The answer is this frame's if you do, which is what
/// makes painting a band behind the text in the same frame possible.
[[nodiscard]] inline std::vector<RectangleType>
text_rects(const Entity &entity, size_t begin, size_t end, FontManager &fonts,
           const Theme &theme, float screen_height) {
  if (!entity.has<HasLabel>() || !entity.has<UIComponent>() ||
      entity.has<HasCheckboxMark>() || entity.has<HasTextUnitMotion>() ||
      entity.has<HasDragPreview>() || detail::is_hidden_for_render(entity))
    return {};
  const UIComponent &cmp = entity.get<UIComponent>();
  if (cmp.computed[Axis::X] <= 0.f || cmp.computed[Axis::Y] <= 0.f)
    return {};
  const detail::LabelScreenBox where =
      detail::label_screen_box(entity, cmp, theme.ui_scale);
  if (where.rotation != 0.f || where.draw_rect.width <= 0.f ||
      where.draw_rect.height <= 0.f)
    return {};
  const detail::LabelLayout layout = detail::layout_entity_label(
      entity, fonts, theme, screen_height, where.draw_rect, Color{},
      entity.get<HasLabel>().effects(), false);
  auto rects = layout.rects_for(begin, end);
  if (where.matrix)
    for (auto &rect : rects)
      rect = detail::entity_space_to_screen(entity, where.matrix->bounds(rect));
  return rects;
}

/// text_rects() against the app's own FontManager, theme and resolution
/// singletons, which is what init_ui_plugin() registered. Empty when no
/// FontManager is registered; the overload above is for an app that
/// keeps its own.
[[nodiscard]] inline std::vector<RectangleType>
text_rects(const Entity &entity, size_t begin, size_t end) {
  auto *fonts = EntityHelper::get_singleton_cmp<FontManager>();
  if (!fonts)
    return {};
  float screen_height = 720.f;
  if (auto *res = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>())
    screen_height = static_cast<float>(res->current_resolution.height);
  const Theme &theme = entity.has<HasThemeSnapshot>()
                           ? entity.get<HasThemeSnapshot>().theme
                           : imm::ThemeDefaults::get().theme;
  return text_rects(entity, begin, end, *fonts, theme, screen_height);
}

} // namespace ui
} // namespace afterhours

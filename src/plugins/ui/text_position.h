#pragma once

// Where a label sits inside its box, and whether it fits.
//
// Measuring and alignment, no drawing. Both renderers ask, autolayout
// neighbours ask, and a text field asks to put its caret where the glyphs
// will be. The field used to include the whole renderer for this one
// answer.

#include <algorithm>
#include <cstdlib>
#include <string>
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
#include <unordered_map>
#include <unordered_set>

#include "fmt/format.h"
#endif

#include "../../logging.h"
#include "../../warn_once.h"
#include "text_selection.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {

// Auto-fit's floor, matching TypographyScale::MIN_ACCESSIBLE_SIZE_720P.
#ifndef AFTERHOURS_MIN_FONT_SIZE
#define AFTERHOURS_MIN_FONT_SIZE 16.0f
#endif
constexpr float MIN_FONT_SIZE = AFTERHOURS_MIN_FONT_SIZE;

// Where a label sits inside its box. Device pixels, so it does not scale.
inline constexpr float kTextInset = 5.f;

// kTextInset, or less on a box too small to spend it.
inline Vector2Type text_inset_for(const RectangleType &rect) {
  if (rect.width <= 0.0f || rect.height <= 0.0f)
    return Vector2Type{0.0f, 0.0f};
  return Vector2Type{std::min(kTextInset, rect.width * 0.4f),
                     std::min(kTextInset, rect.height * 0.4f)};
}

struct TextPositionResult {
  RectangleType rect;
  bool text_fits; // false if font was clamped to minimum (text won't fit)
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
                 const TextEffects &effects = {}) {
  // Early return for empty text - prevents infinite loop in font size
  // calculation
  if (text.empty()) {
    return TextPositionResult{
        .rect =
            RectangleType{
                .x = container.x + margin_px.x,
                .y = container.y + margin_px.y,
                .width = MIN_FONT_SIZE,
                .height = MIN_FONT_SIZE,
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
                .width = MIN_FONT_SIZE,
                .height = MIN_FONT_SIZE,
            },
        .text_fits = false,
    };
  }
  // TODO add some caching here?

  float font_size;
  bool text_fits;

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
    const auto measured = [&](const std::string &s) {
      Vector2Type v = measure_text(font, s.c_str(), size, 1.f + extra_spacing);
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
    float low = MIN_FONT_SIZE;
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
                 MIN_FONT_SIZE);
      }
#endif
    }
  }

  // Measure with final font size for accurate positioning. The height
  // stays the face's own even under a pinned row: glyphs centre in the box
  // by where they actually are, while the row says what they occupy.
  Vector2Type text_size =
      measure_text(font, text.c_str(), font_size, 1.f + extra_spacing);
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

} // namespace ui
} // namespace afterhours

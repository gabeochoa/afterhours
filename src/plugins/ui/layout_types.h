#pragma once

#include <optional>
#include <ostream>
#include <string_view>

#include "../../logging.h" // defines AFTER_HOURS_HAS_FORMAT

// std::formatter specializations below need <format>; on toolchains without it
// (gcc 11/12 etc.) logging is no-op anyway, so skip them. See logging.h.
#if AFTER_HOURS_HAS_FORMAT
#include <format>
#endif

namespace afterhours {

namespace ui {

/// Controls how pixel values are resolved during layout.
///
/// - Proportional: pixels() = fixed hardware pixels. h720()/screen_pct() scale
///   with resolution. Good for games rendering to a reference resolution.
///
/// - Adaptive: pixels() = logical pixels scaled by ui_scale. Resolution changes
///   reflow layout without changing element sizes. Like how the web works:
///   Ctrl+/- changes ui_scale (zoom), window resize changes available space.
///
/// design_px() is a unit, not a third mode: in Proportional it uses the one
/// uniform scale that fits a 1280x720 stage on screen, and in Adaptive it
/// becomes the logical pixels that mode already means. native_px() is the
/// remaining spelling, for a size no scaling mode may touch.
enum class ScalingMode {
  Proportional, // Current/default. Resolution scales everything.
  Adaptive, // Web-like. ui_scale controls element sizes, resolution reflows.
};

enum struct Dim {
  None,
  Pixels,
  Text,
  Percent,
  Children,
  ScreenPercent,
  Expand, // Fill remaining space proportionally by weight (like CSS flex-grow)
  Design, // 1280x720 design units, one uniform min-scale on both axes
  NativePixels, // Screen pixels in every scaling mode
};

inline std::ostream &operator<<(std::ostream &os, const Dim &dim) {
  switch (dim) {
  case Dim::None:
    os << "None";
    break;
  case Dim::Pixels:
    os << "Pixels";
    break;
  case Dim::Text:
    os << "Text";
    break;
  case Dim::Percent:
    os << "Percent";
    break;
  case Dim::Children:
    os << "Children";
    break;
  case Dim::ScreenPercent:
    os << "ScreenPercent";
    break;
  case Dim::Expand:
    os << "Expand";
    break;
  case Dim::Design:
    os << "Design";
    break;
  case Dim::NativePixels:
    os << "NativePixels";
    break;
  }
  return os;
}

// Where an absolute element sits in its parent's content box, named
// horizontal first and vertical second. The four corners keep the values
// they always had; the edge and center anchors complete the 3x3 set.
//
// Each axis reads its offset the same way. Leading and Top count in from the
// start edge, Trailing and Bottom count back from the far edge, and Center
// shifts away from the middle, with a positive offset moving right or down.
// A percent offset is a fraction of the parent's content box on that axis.
enum struct AbsoluteAnchor {
  LeadingTop,
  TrailingTop,
  LeadingBottom,
  TrailingBottom,
  CenterTop,
  LeadingCenter,
  Center,
  TrailingCenter,
  CenterBottom,
};

enum class ScreenReference { LayoutAxis, Height };

struct Size {
  Dim dim = Dim::None;
  float value = -1;
  float strictness = 1.f;
  ScreenReference screen_reference = ScreenReference::LayoutAxis;
  std::optional<float> adaptive_pixels;
};

inline std::ostream &operator<<(std::ostream &os, const Size &size) {
  os << "Size(dim: " << size.dim << ", value: " << size.value
     << ", strictness: " << size.strictness << ", screen_reference: "
     << (size.screen_reference == ScreenReference::Height ? "Height" : "LayoutAxis") << ")";
  return os;
}

} // namespace ui
} // namespace afterhours

// Define formatters for Dim and Size BEFORE they are used in log statements
#if AFTER_HOURS_HAS_FORMAT
namespace std {
template <> struct formatter<afterhours::ui::Dim> {
  constexpr auto parse(std::format_parse_context &ctx) { return ctx.begin(); }

  auto format(afterhours::ui::Dim dim, std::format_context &ctx) const {
    std::string_view name = "Unknown";
    switch (dim) {
    case afterhours::ui::Dim::None:
      name = "None";
      break;
    case afterhours::ui::Dim::Pixels:
      name = "Pixels";
      break;
    case afterhours::ui::Dim::Text:
      name = "Text";
      break;
    case afterhours::ui::Dim::Percent:
      name = "Percent";
      break;
    case afterhours::ui::Dim::Children:
      name = "Children";
      break;
    case afterhours::ui::Dim::ScreenPercent:
      name = "ScreenPercent";
      break;
    case afterhours::ui::Dim::Expand:
      name = "Expand";
      break;
    case afterhours::ui::Dim::Design:
      name = "Design";
      break;
    case afterhours::ui::Dim::NativePixels:
      name = "NativePixels";
      break;
    }
    return std::format_to(ctx.out(), "{}", name);
  }
};

template <> struct formatter<afterhours::ui::Size> {
  constexpr auto parse(std::format_parse_context &ctx) { return ctx.begin(); }

  auto format(const afterhours::ui::Size &size,
              std::format_context &ctx) const {
    return std::format_to(ctx.out(), "Size(dim: {}, value: {}, strictness: {}, screen_reference: {})",
                          size.dim, size.value, size.strictness,
                          size.screen_reference == afterhours::ui::ScreenReference::Height
                              ? "Height" : "LayoutAxis");
  }
};
} // namespace std
#endif // AFTER_HOURS_HAS_FORMAT

// Reopen namespace to continue with functions that use logging
namespace afterhours {
namespace ui {

inline Size pixels(const float value, const float strictness = 1.f) {
  return ui::Size{
      .dim = ui::Dim::Pixels, .value = value, .strictness = strictness};
}

inline Size percent(const float value, const float strictness = 1.f) {
  if (value > 1.f) {
    log_warn("Value should be between 0 and 1");
  }
  return ui::Size{
      .dim = ui::Dim::Percent, .value = value, .strictness = strictness};
}

inline Size screen_pct(const float value, const float strictness = 0.9f) {
  if (value > 1.f) {
    log_warn("Value should be between 0 and 1");
  }
  return ui::Size{
      .dim = ui::Dim::ScreenPercent, .value = value, .strictness = strictness};
}

inline Size screen_height_pct(const float value, const float strictness = 0.9f) {
  auto size = screen_pct(value, strictness);
  size.screen_reference = ScreenReference::Height;
  return size;
}

inline Size children(const float value = -1) {
  return ui::Size{.dim = ui::Dim::Children, .value = value};
}

/// Expand to fill remaining space proportionally by weight.
/// Like CSS flex-grow: elements with expand(2) get twice the space of
/// expand(1). Weight must be positive (default 1.0).
inline Size expand(const float weight = 1.f) {
  if (weight <= 0.f) {
    log_warn("Expand weight must be positive, got {}", weight);
  }
  return ui::Size{.dim = ui::Dim::Expand, .value = weight, .strictness = 0.f};
}

/// Alias for expand() matching CSS flex-grow terminology.
inline Size flex_grow(const float weight = 1.f) { return expand(weight); }

inline Size h720(const float px) { return screen_pct(px / 720.f); }
inline Size w1280(const float px) { return screen_pct(px / 1280.f); }

// The stage design_px() is measured against. Fixed, because a Size carries
// no room for a reference resolution and a second hidden one is how two unit
// systems start; a screen authored at another size uses percent()/expand()
// inside its own root, or scales its numbers once.
inline constexpr float DESIGN_WIDTH = 1280.f;
inline constexpr float DESIGN_HEIGHT = 720.f;

// One scale for both axes: the largest 1280x720 stage that fits. w1280/h720
// each follow their own axis, which is what lets a box outgrow its parent at
// 4:3 -- width shrinks with the window while height does not. A missing or
// degenerate screen answers 1 rather than collapsing the layout to nothing.
inline float design_scale(float screen_width, float screen_height) {
  if (!(screen_width > 0.f) || !(screen_height > 0.f))
    return 1.f;
  const float by_width = screen_width / DESIGN_WIDTH;
  const float by_height = screen_height / DESIGN_HEIGHT;
  return by_width < by_height ? by_width : by_height;
}

// What one design unit is worth on screen for a component in this mode.
// Adaptive has already said the window does not size elements, so a design
// unit is a logical pixel there and ui_scale is the only scale.
inline float design_scale(ScalingMode mode, float ui_scale,
                          float screen_width, float screen_height) {
  return mode == ScalingMode::Adaptive
             ? ui_scale
             : design_scale(screen_width, screen_height);
}

/// Size in 1280x720 design units. Both axes take the same min-scale, so a
/// 850x100 box stays 850x100 in design space at 4:3, 16:9 and taller, and
/// the bars are the only thing a resize changes. Grid snapping leaves it
/// alone for the same reason it leaves pixels() alone: the author wrote a
/// number, and 850 snapping to 852 was most of why screens hand-wrote
/// pixels(v * s) instead.
inline Size design_px(const float value, const float strictness = 1.f) {
  return ui::Size{
      .dim = ui::Dim::Design, .value = value, .strictness = strictness};
}

/// Screen pixels whatever the scaling mode says. pixels() already means
/// that in Proportional, but Adaptive multiplies it by ui_scale, so a 1px
/// rule or a fixture pinned to device pixels needs this spelling.
inline Size native_px(const float value, const float strictness = 1.f) {
  return ui::Size{.dim = ui::Dim::NativePixels,
                  .value = value,
                  .strictness = strictness};
}

// A size layout can answer without a parent, children or measured text.
// Widgets that read a caller's size before layout exists ask this, so adding
// a unit does not leave five of them treating it as unset.
inline bool resolves_without_tree(Dim dim) {
  return dim == Dim::Pixels || dim == Dim::ScreenPercent ||
         dim == Dim::Design || dim == Dim::NativePixels;
}

// The author wrote an exact number in some space, as opposed to a share of
// something. Grid snapping, touch-target floors and the like key off this.
inline bool is_exact_size(Dim dim) {
  return dim == Dim::Pixels || dim == Dim::Design ||
         dim == Dim::NativePixels;
}

// The same unit carrying a new number, for a widget adjusting a caller's
// size. Re-tagging the result pixels() would quietly move a design size into
// screen space, which is the bug this exists to prevent.
inline Size with_value(Size size, float value) {
  size.value = value;
  return size;
}

namespace detail {
// Design needs both screen axes, and the older resolve signatures carry one
// axis plus the height. A caller that cannot name the width gets told,
// because guessing it from the height would hand back exactly the per-axis
// answer design units exist to replace.
inline float design_to_pixels(float value, float screen_height,
                              float screen_width) {
  if (!(screen_width > 0.f) || !(screen_height > 0.f)) {
    log_warn("design_px({}) resolved without both screen axes ({}x{}); pass "
             "the screen width as well, or the stage cannot letterbox",
             value, screen_width, screen_height);
    return value;
  }
  return value * design_scale(screen_width, screen_height);
}
} // namespace detail

// Resolve a Size to pixels given a screen dimension (height for h720, width
// for w1280). Does NOT apply ui_scale — use the overload with ScalingMode for
// that, which is also the one that knows what design_px() means in Adaptive.
// screen_width/screen_height name the whole screen: design units need both,
// and screen_dimension alone cannot say which axis it is.
inline float resolve_to_pixels(const Size &size, float screen_dimension,
                               float screen_height = -1.f,
                               float screen_width = -1.f) {
  switch (size.dim) {
  case Dim::Pixels:
  case Dim::NativePixels:
    return size.value;
  case Dim::Design:
    return detail::design_to_pixels(size.value, screen_height, screen_width);
  case Dim::ScreenPercent:
    return size.value * (size.screen_reference == ScreenReference::Height && screen_height >= 0.f
                             ? screen_height : screen_dimension);
  case Dim::Percent:
  case Dim::Children:
  case Dim::Text:
  case Dim::None:
  case Dim::Expand:
    log_warn("Cannot resolve dim {} to pixels - using raw value",
             static_cast<int>(size.dim));
    return size.value;
  }
  return size.value;
}

// Resolve a Size to pixels, applying ui_scale in Adaptive mode.
// Use this overload when resolving sizes that should respect the scaling mode
// (e.g., translate/absolute position values, font sizes for rendering).
inline float resolve_to_pixels(const Size &size, float screen_dimension,
                               ScalingMode mode, float ui_scale,
                               float screen_height = -1.f,
                               float screen_width = -1.f) {
  // Native pixels outrank even an Adaptive spelling of the same size: the
  // caller asked for device pixels, and a second number cannot overrule it.
  if (size.dim == Dim::NativePixels)
    return size.value;
  if (mode == ScalingMode::Adaptive && size.adaptive_pixels.has_value())
    return *size.adaptive_pixels * ui_scale;
  switch (size.dim) {
  case Dim::Pixels:
    if (mode == ScalingMode::Adaptive) {
      return size.value * ui_scale;
    }
    return size.value;
  case Dim::Design:
    // Adaptive screens reflow instead of letterboxing, so the design number
    // is a logical pixel there. That is the opt-out, and it needs no second
    // spelling at the call site.
    return mode == ScalingMode::Adaptive
               ? size.value * ui_scale
               : detail::design_to_pixels(size.value, screen_height,
                                          screen_width);
  case Dim::NativePixels:
    return size.value; // handled above; here so the switch stays exhaustive
  case Dim::ScreenPercent:
    return size.value * (size.screen_reference == ScreenReference::Height && screen_height >= 0.f
                             ? screen_height : screen_dimension);
  case Dim::Percent:
  case Dim::Children:
  case Dim::Text:
  case Dim::None:
  case Dim::Expand:
    log_warn("Cannot resolve dim {} to pixels - using raw value",
             static_cast<int>(size.dim));
    return size.value;
  }
  return size.value;
}

// For a widget that resolves a caller's size only to hand the result back as
// pixels() -- an icon fitted to its button, a frame inset. Layout will apply
// ui_scale to those pixels, so resolving it here as well would apply it
// twice; the mode still matters, because design units are logical pixels in
// Adaptive and a letterboxed scale everywhere else.
inline float resolve_to_logical_pixels(const Size &size,
                                       float screen_dimension,
                                       ScalingMode mode,
                                       float screen_height = -1.f,
                                       float screen_width = -1.f) {
  return resolve_to_pixels(size, screen_dimension, mode, 1.f, screen_height,
                           screen_width);
}

// The one site every font-size resolution should go through.
inline float resolve_font_size(const Size &size, float screen_dimension,
                               ScalingMode mode, float ui_scale, float text_scale,
                               float screen_height = -1.f,
                               float screen_width = -1.f) {
  return resolve_to_pixels(size, screen_dimension, mode, ui_scale,
                           screen_height, screen_width) *
         text_scale;
}

// Shorthand spelling of the 8pt grid. Each step is an alias for the
// DefaultSpacing method of the same rank, so there is one scale rather than
// two that disagree.
enum struct Spacing {
  xs, // tiny:      8px at 720p
  sm, // small:    16px
  md, // medium:   24px
  lg, // large:    32px
  xl, // xlarge:   48px
};

// Defined in styling_defaults.h, which is where DefaultSpacing lives; that
// header includes this one, so the body cannot be written here.
Size spacing_to_size(Spacing spacing);

struct ComponentSize {
  Size x_axis;
  Size y_axis;

  bool is_default = false;
  ComponentSize(std::pair<Size, Size> pair)
      : x_axis(pair.first), y_axis(pair.second) {}
  ComponentSize(Size x, Size y) : x_axis(x), y_axis(y) {}
  ComponentSize(Size x, Size y, bool is_default_)
      : x_axis(x), y_axis(y), is_default(is_default_) {}
  ComponentSize(std::pair<Size, Size> pair, bool is_default_)
      : x_axis(pair.first), y_axis(pair.second), is_default(is_default_) {}

  auto scale_x(float s) {
    if ((x_axis.dim == ui::Dim::Children && x_axis.value < 0) ||
        x_axis.dim == ui::Dim::Text || x_axis.dim == ui::Dim::None) {
      log_warn("Scaling component size with dim {} may be unsupported",
               static_cast<int>(x_axis.dim));
    }
    x_axis.value *= s;
    return ComponentSize(*this);
  }
  auto scale_y(float s) {
    if ((y_axis.dim == ui::Dim::Children && y_axis.value < 0) ||
        y_axis.dim == ui::Dim::Text || y_axis.dim == ui::Dim::None) {
      log_warn("Scaling component size with dim {} may be unsupported",
               static_cast<int>(y_axis.dim));
    }
    y_axis.value *= s;
    return ComponentSize(*this);
  }
};

inline std::ostream &operator<<(std::ostream &os, const ComponentSize &cs) {
  os << "ComponentSize(x: " << cs.x_axis << ", y: " << cs.y_axis << ")";
  return os;
}

inline ComponentSize pixels_xy(float width, float height) {
  return {pixels(width), pixels(height)};
}

inline ComponentSize design_xy(float width, float height) {
  return {design_px(width), design_px(height)};
}

// How a stage treats the window. Letterboxed is the design screen; the other
// two are the opt-outs, named here rather than left as "do not use the
// helper", because a screen that switches between them should not have to
// rebuild its vocabulary to do it.
enum class StageScaling {
  Letterboxed, // Centred 1280x720 stage, uniform min-scale, bars either side
  Adaptive,    // Whole window, logical pixels, layout reflows on resize
  NativePixels, // Whole window, screen pixels, nothing scales at all
};

// Where the stage sits and what one of its units is worth. x/y/width/height
// are screen pixels, the same space rect(), hit testing and on_draw already
// speak, so nothing downstream has to convert.
struct DesignStageGeometry {
  StageScaling scaling = StageScaling::Letterboxed;
  float x = 0.f;
  float y = 0.f;
  float width = DESIGN_WIDTH;
  float height = DESIGN_HEIGHT;
  float scale = 1.f; // screen pixels per stage unit

  // The unit this stage's children should be written in. A screen that says
  // stage.px(850) keeps working when it stops letterboxing.
  [[nodiscard]] Size px(float value) const {
    switch (scaling) {
    case StageScaling::Letterboxed:
      return design_px(value);
    case StageScaling::Adaptive:
      return pixels(value);
    case StageScaling::NativePixels:
      return native_px(value);
    }
    return design_px(value);
  }
  [[nodiscard]] ComponentSize size(float w, float h) const {
    return {px(w), px(h)};
  }
  // For the floats a Size cannot carry yet -- corner radius, shadow radius,
  // a painter's own inset inside on_draw.
  [[nodiscard]] float to_screen(float value) const { return value * scale; }
};

inline DesignStageGeometry design_stage_geometry(float screen_width,
                                                 float screen_height,
                                                 StageScaling scaling =
                                                     StageScaling::Letterboxed,
                                                 float ui_scale = 1.f) {
  DesignStageGeometry stage;
  stage.scaling = scaling;
  if (scaling != StageScaling::Letterboxed) {
    // Both opt-outs take the whole window. Adaptive's scale is ui_scale
    // because its units are logical pixels; native has no scale to report.
    stage.width = screen_width > 0.f ? screen_width : DESIGN_WIDTH;
    stage.height = screen_height > 0.f ? screen_height : DESIGN_HEIGHT;
    stage.scale = scaling == StageScaling::Adaptive ? ui_scale : 1.f;
    return stage;
  }
  stage.scale = design_scale(screen_width, screen_height);
  stage.width = DESIGN_WIDTH * stage.scale;
  stage.height = DESIGN_HEIGHT * stage.scale;
  // Centred in whatever is left. A degenerate screen has no bars to split,
  // so the stage keeps the origin instead of going negative.
  stage.x = screen_width > stage.width ? (screen_width - stage.width) / 2.f
                                       : 0.f;
  stage.y = screen_height > stage.height
                ? (screen_height - stage.height) / 2.f
                : 0.f;
  return stage;
}

inline ComponentSize children_xy() {
  return {
      children(),
      children(),
  };
}

inline Size half_size(Size size) {
  switch (size.dim) {
  case Dim::Children:
  case Dim::Text:
  case Dim::None: {
    log_warn("half size not supported for dim {}", static_cast<int>(size.dim));
  } break;
  case Dim::ScreenPercent:
  case Dim::Percent:
  case Dim::Pixels:
  case Dim::Expand:
  case Dim::Design:
  case Dim::NativePixels:
    return Size{
        .dim = size.dim,
        .value = size.value / 2.f,
        .strictness = size.strictness,
        .screen_reference = size.screen_reference,
        .adaptive_pixels = size.adaptive_pixels.has_value()
                               ? std::optional<float>{*size.adaptive_pixels /
                                                      2.f}
                               : std::nullopt,
    };
  }
  return size;
}

enum struct FlexDirection {
  None = 1 << 0,
  Row = 1 << 1,
  Column = 1 << 2,
};

/// Controls how children are distributed along the main axis (flex direction).
/// Default: FlexStart preserves current behavior (pack items at start).
enum struct JustifyContent {
  FlexStart,    // Pack items at start (default - current behavior)
  FlexEnd,      // Pack items at end
  Center,       // Center items
  SpaceBetween, // Distribute space between items (first and last at edges)
  SpaceAround,  // Distribute space around items (equal space on both sides)
};

/// Controls how children are aligned along the cross axis.
/// Default: FlexStart preserves current behavior.
enum struct AlignItems {
  FlexStart, // Align to start of cross axis (default - current behavior)
  FlexEnd,   // Align to end of cross axis
  Center,    // Center on cross axis
  Stretch,   // Stretch to fill (for items without explicit cross-axis size)
  Baseline,
};

/// Controls how an individual element aligns itself within its parent.
/// Overrides the parent's align_items for this specific element.
/// Auto means inherit from parent's align_items setting.
enum struct SelfAlign {
  Auto,      // Inherit from parent's align_items (default)
  FlexStart, // Align to start of cross axis
  FlexEnd,   // Align to end of cross axis
  Center,    // Center on cross axis - common for centering content containers
  Baseline,
};

/// Controls whether children wrap to new rows/columns when they exceed
/// container size. NoWrap prevents wrapping and generates warnings when
/// overflow would occur.
enum struct FlexWrap {
  Wrap,   // Allow wrapping to new row/column
  NoWrap, // Never wrap - overflow/clip instead. The default, unlike CSS.
};

enum struct Axis {
  X = 0,
  Y = 1,

  left = 2,
  top = 3,

  right = 4,
  bottom = 5,
};

inline std::ostream &operator<<(std::ostream &os, const Axis &axis) {
  switch (axis) {
  case Axis::X:
    os << "X-Axis";
    break;
  case Axis::Y:
    os << "Y-Axis";
    break;
  case Axis::left:
    os << "left";
    break;
  case Axis::right:
    os << "right";
    break;
  case Axis::top:
    os << "top";
    break;
  case Axis::bottom:
    os << "bottom";
    break;
  }
  return os;
}

// Side names are capitalized because a static `left()` would collide with the
// `left` field. Prefer the designated form -- Padding{.left = pixels(10)} --
// which reads the same either way.
struct Padding {
  Size top;
  Size left;
  Size bottom;
  Size right;

  static constexpr Padding all(Size v) { return {v, v, v, v}; }
  static constexpr Padding vertical(Size v) { return {v, {}, v, {}}; }
  static constexpr Padding horizontal(Size v) { return {{}, v, {}, v}; }
  static constexpr Padding Top(Size v) { return {v, {}, {}, {}}; }
  static constexpr Padding Left(Size v) { return {{}, v, {}, {}}; }
  static constexpr Padding Bottom(Size v) { return {{}, {}, v, {}}; }
  static constexpr Padding Right(Size v) { return {{}, {}, {}, v}; }
};

// Same field order as Padding on purpose: the two are interchangeable at most
// call sites, and a positional {a, b, c, d} that means different things in each
// is a mistake nothing would catch.
struct Margin {
  Size top;
  Size left;
  Size bottom;
  Size right;

  static constexpr Margin all(Size v) { return {v, v, v, v}; }
  static constexpr Margin vertical(Size v) { return {v, {}, v, {}}; }
  static constexpr Margin horizontal(Size v) { return {{}, v, {}, v}; }
  static constexpr Margin Top(Size v) { return {v, {}, {}, {}}; }
  static constexpr Margin Left(Size v) { return {{}, v, {}, {}}; }
  static constexpr Margin Bottom(Size v) { return {{}, {}, v, {}}; }
  static constexpr Margin Right(Size v) { return {{}, {}, {}, v}; }
};

// Locks each factory to its side, so the order above cannot drift again.
namespace detail {
constexpr Size kProbe{Dim::Pixels, 7.f, 1.f};
constexpr bool set(Size s) { return s.dim == Dim::Pixels; }

static_assert(set(Padding::Top(kProbe).top) && set(Margin::Top(kProbe).top));
static_assert(set(Padding::Left(kProbe).left) && set(Margin::Left(kProbe).left));
static_assert(set(Padding::Bottom(kProbe).bottom) &&
              set(Margin::Bottom(kProbe).bottom));
static_assert(set(Padding::Right(kProbe).right) &&
              set(Margin::Right(kProbe).right));

constexpr bool only_vertical(auto p) {
  return set(p.top) && set(p.bottom) && !set(p.left) && !set(p.right);
}

constexpr bool only_horizontal(auto p) {
  return set(p.left) && set(p.right) && !set(p.top) && !set(p.bottom);
}

static_assert(only_vertical(Padding::vertical(kProbe)) &&
              only_vertical(Margin::vertical(kProbe)));
static_assert(only_horizontal(Padding::horizontal(kProbe)) &&
              only_horizontal(Margin::horizontal(kProbe)));
} // namespace detail

/// Breakpoint helper for responsive layout decisions.
///
/// In Adaptive mode, the "logical" screen size is screen_size / ui_scale,
/// which represents how much layout space is available (like CSS viewport
/// width when browser is zoomed). Screens can use this to switch layouts:
///
///   auto info = LayoutInfo::from_context(ctx);
///   if (info.is_narrow()) { /* stack vertically */ }
///   else { /* side by side */ }
///
struct LayoutInfo {
  float logical_w = 1280.f;
  float logical_h = 720.f;
  float ui_scale = 1.0f;
  ScalingMode mode = ScalingMode::Proportional;

  /// Create from screen dimensions and theme settings.
  static LayoutInfo make(float screen_w, float screen_h, float ui_scale_,
                         ScalingMode mode_) {
    LayoutInfo info;
    info.ui_scale = ui_scale_;
    info.mode = mode_;
    if (mode_ == ScalingMode::Adaptive && ui_scale_ > 0.f) {
      info.logical_w = screen_w / ui_scale_;
      info.logical_h = screen_h / ui_scale_;
    } else {
      info.logical_w = screen_w;
      info.logical_h = screen_h;
    }
    return info;
  }

  // Common breakpoints (logical pixels)
  bool is_narrow() const { return logical_w < 800.f; }
  bool is_medium() const { return logical_w >= 800.f && logical_w < 1200.f; }
  bool is_wide() const { return logical_w >= 1200.f; }
  bool is_short() const { return logical_h < 600.f; }
};

} // namespace ui

} // namespace afterhours

// std::formatter specialization for Axis to support std::format/log_* macros
#if AFTER_HOURS_HAS_FORMAT
namespace std {
template <> struct formatter<afterhours::ui::Axis> {
  constexpr auto parse(std::format_parse_context &ctx) { return ctx.begin(); }

  auto format(afterhours::ui::Axis axis, std::format_context &ctx) const {
    std::string_view name = "Unknown";
    switch (axis) {
    case afterhours::ui::Axis::X:
      name = "X-Axis";
      break;
    case afterhours::ui::Axis::Y:
      name = "Y-Axis";
      break;
    case afterhours::ui::Axis::left:
      name = "left";
      break;
    case afterhours::ui::Axis::top:
      name = "top";
      break;
    case afterhours::ui::Axis::right:
      name = "right";
      break;
    case afterhours::ui::Axis::bottom:
      name = "bottom";
      break;
    }
    return std::format_to(ctx.out(), "{}", name);
  }
};
} // namespace std
#endif // AFTER_HOURS_HAS_FORMAT

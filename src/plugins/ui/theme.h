#pragma once

#include <algorithm>
#include <bitset>
#include <cassert>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../../vendor/magic_enum/magic_enum.hpp"
#endif

#include "../../corner_geometry.h"
#include "../../transform2d.h"
#include "../color.h"
#include "../language.h" // only needs translation::Language, not translation.h's fmt-heavy machinery

// Seeds Theme::text_inset. 0 means a label sits flush in its own box and any
// breathing room is padding the caller asked for. Define this to 5.f to keep
// the inset the renderer used to apply unconditionally.
#ifndef AFTERHOURS_DEFAULT_TEXT_INSET
#define AFTERHOURS_DEFAULT_TEXT_INSET 0.f
#endif

namespace afterhours {

namespace ui {

enum class ClickActivationMode {
  Default,
  Press,
  Release,
};

// How mouse hover and keyboard focus are highlighted.
//   Split: mouse hover paints a fill (hot_id), keyboard focus draws the ring
//     (visual_focus_id) - two independent indicators (the default/legacy look).
//   FollowsMostRecentInput: one highlight (the focus ring). Moving the mouse
//     drives the ring to the hovered widget; keyboard nav keeps it until the
//     mouse moves again; the separate hover fill is suppressed so both inputs
//     render identically.
/// The parts of a focus ring a desk of tilted objects needs and a plain
/// form never asked for: a spread halo like CSS `box-shadow: 0 0 0 13px`,
/// an offset the ring moves to while the pointer is also over the widget, a
/// brightness lift on the widget itself, and a transition between states.
/// Every field is optional and resolves component, then theme, then off, so
/// an empty style draws the ring this library always drew.
struct FocusRingStyle {
  // Pixels of halo beyond the ring stack. 0 or unset draws none.
  std::optional<float> halo_spread;
  // Unset tints the halo with the focus colour at low alpha.
  std::optional<Color> halo_color;
  // The focus_ring_offset spelling: positive insets, negative outsets. A
  // desk object resting at -5 and opening to -12 on hover sets
  // with_focus_ring_offset(-5) and hover_offset here.
  std::optional<float> hover_offset;
  // 0..1 white lift over the widget while its ring shows.
  std::optional<float> brightness;
  // Seconds for the ring to arrive and for hover to move it. The renderer
  // advances this by UIContext::dt, the same injected delta the rest of the
  // UI uses, so a test sets dt and a frame index rather than sleeping.
  // motion::set_instant(true) -- reduced motion, e2e -- snaps both.
  std::optional<float> transition_seconds;
};

enum class HighlightMode {
  Split,
  FollowsMostRecentInput,
};

// Text stroke/outline configuration for labels
// Renders text with an outline effect by drawing the text at offsets
struct TextStroke {
  Color color = Color{0, 0, 0, 255};
  float thickness = 2.0f;

  bool has_stroke() const { return thickness > 0.0f && color.a > 0; }

  // Factory method for common use case
  static TextStroke with_color(Color c, float t = 2.0f) {
    return TextStroke{c, t};
  }
};

// Text drop shadow configuration for labels.
//
// blur_radius is the standard deviation of a Gaussian, in logical pixels,
// and zero keeps the old hard offset copy. "Soft" used to mean only a
// fainter copy, which is why a bloom had to be faked with a translucent
// stroke; soft() now blurs for real on the backends that can rasterise
// glyphs. See docs/text-effects.md for which those are.
struct TextShadow {
  Color color = Color{0, 0, 0, 128};
  float offset_x = 2.0f;
  float offset_y = 2.0f;
  float blur_radius = 0.0f;

  bool has_shadow() const { return color.a > 0; }

  // The blur the renderer will use. A negative or non-finite radius is no
  // blur rather than a texture of no size, and the cap keeps a stray large
  // number from padding a line into a huge texture.
  float blur_sigma() const {
    return std::isfinite(blur_radius)
               ? std::clamp(blur_radius, 0.0f, 64.0f)
               : 0.0f;
  }

  static TextShadow with_color(Color c, float ox = 2.0f, float oy = 2.0f) {
    return TextShadow{c, ox, oy};
  }

  static TextShadow blurred(Color c, float blur = 6.0f, float ox = 0.0f,
                            float oy = 0.0f) {
    return TextShadow{c, ox, oy, blur};
  }

  static TextShadow soft(float ox = 2.0f, float oy = 2.0f,
                         float blur = 4.0f) {
    return TextShadow{Color{0, 0, 0, 80}, ox, oy, blur};
  }

  static TextShadow hard(float ox = 2.0f, float oy = 2.0f) {
    return TextShadow{Color{0, 0, 0, 180}, ox, oy};
  }
};

// Two-stop fill for the glyphs themselves. Horizontal runs across the
// measured advance of a line, vertical down its measured line height, so
// the stops land where measurement said the text is rather than wherever
// the ink happened to start. Styled runs take the slice of the gradient
// their part of the line occupies, which keeps it continuous.
struct TextGradient {
  Color from{255, 255, 255, 255};
  Color to{255, 255, 255, 255};
  bool horizontal = true;

  bool visible() const { return from.a > 0 || to.a > 0; }

  Color at(float t) const {
    t = std::isfinite(t) ? std::clamp(t, 0.0f, 1.0f) : 0.0f;
    const auto channel = [t](unsigned char a, unsigned char b) {
      return static_cast<unsigned char>(
          std::lround(a + (static_cast<float>(b) - a) * t));
    };
    return Color{channel(from.r, to.r), channel(from.g, to.g),
                 channel(from.b, to.b), channel(from.a, to.a)};
  }

  // The part of this gradient covering [begin, end] of a line, as
  // fractions of that line. A vertical gradient is the same for every run.
  TextGradient slice(float begin, float end) const {
    if (!horizontal)
      return *this;
    return TextGradient{at(begin), at(end), true};
  }
};

// A pair of tinted copies either side of the text, first at -offset and
// second at +offset, with the fill drawn over both. One cyan shadow was
// the closest a game could get before, and it reads as a shadow rather
// than as fringing.
struct TextChromatic {
  Color first{0, 230, 255, 190};
  Color second{255, 40, 90, 190};
  float offset_x = 2.0f;
  float offset_y = 0.0f;

  bool visible() const { return first.a > 0 || second.a > 0; }
};

// How far the decoration paints past the text box, per side. The label clip
// grows by this and then still meets any ancestor clip, because a blur
// scissored to the glyphs it came from isn't a blur.
struct TextPaintExtent {
  float left = 0.0f;
  float top = 0.0f;
  float right = 0.0f;
  float bottom = 0.0f;

  bool any() const { return left > 0 || top > 0 || right > 0 || bottom > 0; }
};

// Display-type effects for one label, as one config rather than four
// unrelated fields. They're one config because they share a draw: the
// renderer rasterises a line once and then blurs, tints, gradients and
// squeezes that one raster, so the four can't drift apart in placement.
//
// Only horizontal_scale changes measurement, and it changes all of it --
// layout, wrapping, ellipsis, alignment, selection and the overflow
// indicator all see the squeezed advance. Shadow, gradient and fringing
// paint past the advance without moving anything, the way CSS text-shadow
// behaves, so a Dim::Text box stays the size of the text.
struct TextEffects {
  float horizontal_scale = 1.0f;
  // Word-art lean, in degrees, applied to the glyphs and everything
  // decorating them but not to the box. Negative leans the top to the
  // right, the way an italic does. Like the shadow it doesn't change
  // measurement, so a skewed label needs room in its box for the lean;
  // transformed_bounds() says how much.
  float skew_x = 0.0f;
  std::optional<TextShadow> shadow;
  std::optional<TextGradient> gradient;
  std::optional<TextChromatic> chromatic;

  // The scale every measurement and draw uses. Zero, negative and
  // non-finite scales mean "no squeeze": a label that measures nothing
  // wide because a tuning value went through zero is a worse surprise.
  float scale_x() const {
    if (!std::isfinite(horizontal_scale) || horizontal_scale <= 0.0f)
      return 1.0f;
    return std::clamp(horizontal_scale, 0.05f, 8.0f);
  }

  bool has_shadow() const { return shadow.has_value() && shadow->has_shadow(); }
  bool has_gradient() const {
    return gradient.has_value() && gradient->visible();
  }
  bool has_chromatic() const {
    return chromatic.has_value() && chromatic->visible();
  }
  bool any() const {
    return scale_x() != 1.0f || skew_x != 0.0f || has_shadow() ||
           has_gradient() || has_chromatic();
  }
  // The lean itself, about the middle of the box, so a centred label
  // stays centred instead of sliding sideways as it leans.
  Transform2D skew_transform(RectangleType rect) const {
    return Transform2D::about(
        {rect.x + rect.width * 0.5f, rect.y + rect.height * 0.5f},
        Transform2D::skew_deg(skew_x, 0.0f));
  }
  // Where the decorated text actually paints: the box grown by whatever
  // the shadow, stroke and fringing add, then leaned. Layout audits and
  // the label clip both want this, because the unleaned box is narrower
  // than the ink by the whole lean.
  RectangleType transformed_bounds(
      RectangleType rect,
      const std::optional<TextStroke> &stroke = std::nullopt) const {
    const TextPaintExtent e = paint_extent(stroke);
    const RectangleType grown{rect.x - e.left, rect.y - e.top,
                              rect.width + e.left + e.right,
                              rect.height + e.top + e.bottom};
    return skew_x == 0.0f ? grown : skew_transform(rect).bounds(grown);
  }
  // A plain hard shadow needs no raster, so it keeps the direct text draw
  // it has always had. Everything else goes through the shared one.
  bool needs_raster() const {
    return scale_x() != 1.0f || has_gradient() || has_chromatic() ||
           (has_shadow() && shadow->blur_sigma() > 0.0f);
  }

  TextPaintExtent
  paint_extent(const std::optional<TextStroke> &stroke = std::nullopt) const {
    TextPaintExtent out;
    const auto grow = [&out](float l, float t, float r, float b) {
      out.left = std::max(out.left, l);
      out.top = std::max(out.top, t);
      out.right = std::max(out.right, r);
      out.bottom = std::max(out.bottom, b);
    };
    if (has_shadow()) {
      // Three standard deviations is where the Gaussian stops being
      // visible in 8-bit alpha, and it's the padding the texture gets.
      const float spread = 3.0f * shadow->blur_sigma();
      grow(std::max(0.0f, spread - shadow->offset_x),
           std::max(0.0f, spread - shadow->offset_y),
           std::max(0.0f, spread + shadow->offset_x),
           std::max(0.0f, spread + shadow->offset_y));
    }
    if (has_chromatic()) {
      const float x = std::abs(chromatic->offset_x);
      const float y = std::abs(chromatic->offset_y);
      grow(x, y, x, y);
    }
    if (stroke.has_value() && stroke->has_stroke()) {
      const float t = stroke->thickness;
      grow(t, t, t, t);
    }
    return out;
  }

  TextEffects &with_skew_x(float degrees) {
    skew_x = degrees;
    return *this;
  }
  TextEffects &with_horizontal_scale(float scale) {
    horizontal_scale = scale;
    return *this;
  }
  TextEffects &with_shadow(const TextShadow &value) {
    shadow = value;
    return *this;
  }
  TextEffects &with_gradient(Color from, Color to, bool horizontal = true) {
    gradient = TextGradient{from, to, horizontal};
    return *this;
  }
  TextEffects &with_chromatic(Color first, Color second,
                              float offset_x = 2.0f, float offset_y = 0.0f) {
    chromatic = TextChromatic{first, second, offset_x, offset_y};
    return *this;
  }
};

// Font configuration for a specific language
struct FontConfig {
  // TODO: Investigate using FontID enum instead of strings for type safety
  std::string font_name;   // Key in FontManager
  float size_scale = 1.0f; // Multiplier for this font's visual size

  FontConfig() = default;
  FontConfig(const std::string &name, float scale = 1.0f)
      : font_name(name), size_scale(scale) {}
};

// Font sizing with auto-interpolation for missing values
// Positive values = user-set, negative values = interpolated
// Call finalize() after setting values to compute interpolated ones
struct FontSizing {
  float small = -14.0f;  // Default interpolated
  float medium = -20.0f; // Default interpolated
  float large = -28.0f;  // Default interpolated
  float xl = -38.0f;     // Default interpolated

  enum class Tier { Small, Medium, Large, XL };

  // Returns the font size for a tier (always positive)
  float get(Tier tier) const {
    switch (tier) {
    case Tier::Small:
      return std::abs(small);
    case Tier::Medium:
      return std::abs(medium);
    case Tier::Large:
      return std::abs(large);
    case Tier::XL:
      return std::abs(xl);
    }
    return std::abs(medium);
  }

  // Check if a value was user-set (positive) vs interpolated (negative)
  bool is_user_set(Tier tier) const {
    switch (tier) {
    case Tier::Small:
      return small > 0;
    case Tier::Medium:
      return medium > 0;
    case Tier::Large:
      return large > 0;
    case Tier::XL:
      return xl > 0;
    }
    return false;
  }

  // clang-format off
  // Compute interpolated values from user-set ones
  FontSizing &finalize() {
    // Find first and last user-set tier indices
    int first = (small > 0) ? 0 : (medium > 0) ? 1 : (large > 0) ? 2 : (xl > 0) ? 3 : -1;
    int last = (xl > 0) ? 3 : (large > 0) ? 2 : (medium > 0) ? 1 : (small > 0) ? 0 : -1;

    if (first < 0) return *this;  // No user values, keep defaults

    float first_val = (first == 0) ? small : (first == 1) ? medium : (first == 2) ? large : xl;

    if (first == last) {  // One value - use for all unset
      if (small < 0) small = -first_val;
      if (medium < 0) medium = -first_val;
      if (large < 0) large = -first_val;
      if (xl < 0) xl = -first_val;
      return *this;
    }

    float last_val = (last == 0) ? small : (last == 1) ? medium : (last == 2) ? large : xl;
    float step = (last_val - first_val) / float(last - first);

    if (small < 0) small = -(first_val + step * (0 - first));
    if (medium < 0) medium = -(first_val + step * (1 - first));
    if (large < 0) large = -(first_val + step * (2 - first));
    if (xl < 0) xl = -(first_val + step * (3 - first));
    return *this;
  }
  // clang-format on
};

using FontSize = FontSizing::Tier;

// How a tooltip is painted. Every field resolves on its own: the widget's,
// then Theme::tooltip_style, then what tooltips always did. An empty style
// everywhere is exactly the old tooltip. Sizes are pixels, like
// Theme::corner_radius.
//
// A word processor sets square, pale-yellow tooltips on its theme once. A
// marker that needs its own paint sets it through
// ComponentConfig::with_tooltip_style, and the fields it leaves alone still
// come from the theme, so it doesn't have to rewrite the theme radius after
// building its tabs just to round the tooltips.
struct TooltipStyle {
  // 0 is square. Setting a radius turns every corner on unless
  // rounded_corners says otherwise, so a theme with corners off can't
  // quietly veto it. A non-finite radius is square.
  std::optional<float> corner_radius;
  std::optional<std::bitset<4>> rounded_corners;
  std::optional<int> segments;
  std::optional<Color> background;
  // Unset picks readable text against the resolved background, so changing
  // only the background can't strand dark text on a dark tooltip.
  std::optional<Color> text;
  std::optional<Color> border;
  // Unset keeps the hairline outline. 0 draws no border at all.
  std::optional<float> border_thickness;
  // Four radii and a curve, when one radius isn't the shape. Radii win over
  // corner_radius; the mask still applies, and an unset curve takes the
  // theme's, so a continuous-corner app doesn't get circular tooltips.
  std::optional<CornerRadii> corner_radii;
  std::optional<CornerCurve> corner_curve;

  bool empty() const {
    return !corner_radius && !rounded_corners && !segments && !background &&
           !text && !border && !border_thickness && !corner_radii &&
           !corner_curve;
  }
};

// What a tier of type looks like beyond its size. Size alone left every
// app restating "headings are semibold, a little tight, and stack
// closer" at each call site, and the copies drifted.
//
// tracking_em unset keeps the historical pixel spacing; 0 is a real
// answer (the face's own advances, no constant). leading is a multiple
// of the font size, 0 for the face's own line height.
struct FontTier {
  colors::FontWeight weight = colors::FontWeight::Regular;
  std::optional<float> tracking_em;
  float leading = 0.f;
};

// The four tiers, sized by FontSizing and styled here. The defaults are
// ordinary interface type: small text opens up a touch and stacks
// looser, display sizes carry weight and tighten. Nothing reads them
// until a config asks for a tier with with_font_tier(), so an app that
// only ever sized text sees no change.
struct FontTiers {
  FontTier small{colors::FontWeight::Regular, 0.01f, 1.4f};
  FontTier medium{colors::FontWeight::Regular, 0.f, 1.35f};
  FontTier large{colors::FontWeight::SemiBold, -0.01f, 1.2f};
  FontTier xl{colors::FontWeight::SemiBold, -0.02f, 1.1f};

  const FontTier &get(FontSizing::Tier tier) const {
    switch (tier) {
    case FontSizing::Tier::Small:
      return small;
    case FontSizing::Tier::Medium:
      return medium;
    case FontSizing::Tier::Large:
      return large;
    case FontSizing::Tier::XL:
      return xl;
    }
    return medium;
  }
};

struct Theme {
  enum struct Usage {
    Font,
    DarkFont,
    FontMuted, // New: for secondary/muted text
    Background,
    Surface, // New: for cards/panels (slightly different from background)
    Primary,
    Secondary,
    Accent,
    Error,
    // Without these a consumer routes status through whatever is to hand.
    Success,
    Warning,
    Focus, // Dedicated focus ring color for accessibility

    //
    Custom,
    Default,
    None,
  };

  static bool is_valid(Usage cu) {
    switch (cu) {
    case Usage::Font:
    case Usage::DarkFont:
    case Usage::FontMuted:
    case Usage::Background:
    case Usage::Surface:
    case Usage::Primary:
    case Usage::Secondary:
    case Usage::Accent:
    case Usage::Error:
    case Usage::Success:
    case Usage::Warning:
    case Usage::Focus:
      return true;
    case Usage::Custom:
    case Usage::Default:
    case Usage::None:
      return false;
    };
    return false;
  }

  // Light and dark text candidates for automatic contrast selection
  Color font{235, 240, 247, 255};
  Color darkfont{25, 32, 44, 255}; // Near-black - for light backgrounds
  Color font_muted{179, 190, 205, 255}; // Gray - for secondary text
  Color background{16, 22, 31, 255}; // Dark gray
  Color surface{25, 34, 47, 255}; // Slightly lighter gray

  Color primary{53, 101, 201, 255}; // Blue
  Color secondary{47, 61, 80, 255}; // Dark blue
  Color accent{130, 179, 255, 255};
  Color error{192, 57, 71, 255}; // Red
  Color success{43, 126, 87, 255}; // Green
  Color warning{178, 116, 23, 255}; // Amber
  Color focus{155, 199, 255, 255};
  Color selection{70, 130, 220, 110}; // Selection highlight

  std::optional<Color> border;
  std::optional<Color> border_muted;
  std::optional<Color> surface_raised;
  float panel_corner_radius = 12.f;
  // Empty by default: tooltips keep the raised surface, automatic text,
  // subtle border and theme corners they have always had.
  TooltipStyle tooltip_style;

  float divider_min_hit_thickness = 12.f;

  Color raised_surface() const {
    if (surface_raised) return *surface_raised;
    return colors::mix(surface, colors::auto_text_color(surface, font, darkfont),
                       0.06f);
  }

  Color control_border(Color on_surface) const {
    if (border) return *border;
    return colors::ensure_contrast(
        colors::mix(on_surface, colors::auto_text_color(on_surface, font, darkfont),
                    0.4f), on_surface, 3.f);
  }

  Color control_border() const { return control_border(surface); }

  Color subtle_border() const {
    if (border_muted && !high_contrast) return *border_muted;
    // A 16% mix is a suggestion of a border; high contrast asks for one.
    return high_contrast ? control_border(surface)
                         : colors::mix(surface,
                                       colors::auto_text_color(surface, font, darkfont),
                                       0.16f);
  }

  // OS accessibility switches (os::accessibility()). Flags alone would be
  // a promise the renderer does not keep, so applying them moves the
  // colours: transparency becomes opaque, text and focus are pushed to a
  // measured contrast against the surfaces they sit on.
  bool reduce_transparency = false;
  bool high_contrast = false;

  Theme &apply_accessibility(bool transparency, bool contrast) {
    reduce_transparency = transparency;
    high_contrast = contrast;
    if (transparency) {
      for (Color *c : {&font, &darkfont, &font_muted, &background, &surface,
                       &primary, &secondary, &accent, &error, &success,
                       &warning, &focus, &selection})
        c->a = 255;
      if (border) border->a = 255;
      if (border_muted) border_muted->a = 255;
      if (surface_raised) surface_raised->a = 255;
    }
    if (contrast) {
      font = colors::ensure_contrast(font, background, 7.f);
      font = colors::ensure_contrast(font, surface, 7.f);
      font_muted = colors::ensure_contrast(font_muted, surface, 4.5f);
      focus = colors::ensure_contrast(focus, surface, 4.5f);
      accent = colors::ensure_contrast(accent, surface, 4.5f);
      focus_ring_thickness = std::max(focus_ring_thickness, 3.f);
    }
    return *this;
  }

  // Get a reference to a color by usage
  // Returns primary for Custom/Default/None (invalid usages)
  Color &color_ref(Usage cu) {
    switch (cu) {
    case Usage::Font:
      return font;
    case Usage::DarkFont:
      return darkfont;
    case Usage::FontMuted:
      return font_muted;
    case Usage::Background:
      return background;
    case Usage::Surface:
      return surface;
    case Usage::Primary:
      return primary;
    case Usage::Secondary:
      return secondary;
    case Usage::Accent:
      return accent;
    case Usage::Error:
      return error;
    case Usage::Success:
      return success;
    case Usage::Warning:
      return warning;
    case Usage::Focus:
      return focus;
    default:
      return primary;
    }
  }

  const Color &color_ref(Usage cu) const {
    return const_cast<Theme *>(this)->color_ref(cu);
  }

  // Set a color by usage
  void set_color(Usage cu, const Color &c) { color_ref(cu) = c; }

  // Focus ring configuration
  // Whether WidgetUp/WidgetDown also move between widgets. Default true (the
  // long-standing behaviour). An app with its own directional navigation sets
  // this false so process_tabbing leaves the arrow keys alone, instead of the
  // app having to consume them first and win a race for a single-slot action.
  bool arrows_tab = true;
  float focus_ring_thickness =
      3.0f; // Thickness of focus ring outline (2-3px for visibility)
  bool focus_ring_contrast = true;
  // The classic dotted focus rect, following rounded corners as one run.
  // A bool rather than BorderStyle: theme.h can't see that enum, since
  // components.h includes this file, and a dashed ring would also need a
  // pattern nobody has asked for. Contrast edges take the same dots, or
  // the hairlines would fence them in solid.
  bool focus_ring_dotted = false;
  float focus_ring_offset =
      4.0f; // Distance from element edge to focus ring. Positive insets (ring
            // inside bounds); negative outsets, for a halo around small
            // controls. Set focus_ring_thickness to 0 to disable the ring.
  FocusRingStyle focus_ring_style;

  ClickActivationMode click_activation_mode = ClickActivationMode::Press;

  // The focused text field's border, for an app rather than a field. These
  // were Border::all(accent, 2px) written into both text widgets, so a
  // sunken square field grew a modern accent outline the moment you clicked
  // it. Unset colour is the accent, 2px solid is what both widgets drew, and
  // thickness 0 leaves the resting edge alone. A bool for the style because
  // theme.h can't see BorderStyle; components.h includes this file.
  std::optional<Color> text_focus_border_color;
  float text_focus_border_thickness = 2.0f;
  bool text_focus_border_dotted = false;
  // Interaction feedback, all off by default. Flipping any of these for every
  // app is a defaults decision; this is only the capability, and the motion
  // ones need ui_motion.h to wire their tracks.
  float press_scale = 1.0f;        // e.g. 0.97 while a widget is pressed
  float hover_motion_seconds = 0.f; // e.g. 0.15 to crossfade hover
  bool focus_ring_motion = false;   // ring springs between widgets
  // How far past its hit rect a pressed widget stays hot, e.g. 10. Unset
  // keeps the old lock, where a press stays hot however far you drag.
  std::optional<float> click_hysteresis_px;

  float text_area_line_height_ratio = 0.f; // 0 = fixed 20px text-area row
                                           // height; >0 = ratio x font size
  // The caret both text widgets draw. Unset ink is the field's text colour,
  // which is what they always used; selection above is the band, and the
  // widgets used to hard-code its value beside it.
  std::optional<Color> caret;
  float caret_width = 2.f;

  HighlightMode highlight_mode = HighlightMode::Split;

  // Disabled element styling.
  // When with_disabled(true) is set on a ComponentConfig:
  //  1. The background color is desaturated using disabled_opacity
  //  2. The color is shifted toward grayscale (50% desaturation)
  //  3. The element does NOT respond to hover or click
  //  4. Focus cannot move to it, by Tab or by pointer; disabling the
  //     focused control hands focus to whoever followed it
  float disabled_opacity = 0.3f;
  // How far disabled TEXT darkens. A second number on purpose, now that both
  // are named: disabled_opacity mixes a fill toward the background and drops
  // its alpha to a third, which on text is not a muted label but an
  // unreadable one, and the 0.5 this replaces was a literal in the renderer
  // that no theme could reach. A widget with filed tokens states its own
  // colours instead (with_disabled_background / with_disabled_text_color).
  float disabled_text_darken = 0.5f;

  // ===== UI Scale =====
  // Controls the size of pixel-based UI elements in Adaptive scaling mode.
  // 1.0 = 100% (default), 1.5 = 150%, etc.
  // In Proportional mode this is ignored. In Adaptive mode, all pixels()
  // values are multiplied by this factor (like browser Ctrl+/- zoom).
  float ui_scale = 1.0f;

  float text_scale = 1.0f;

  // ===== Text inset =====
  // Space reserved between a label and its own box, on each side, in
  // unscaled pixels. This used to be a hardcoded 5 inside the renderer that
  // no caller could reach: padding on a label-only element did nothing,
  // right-aligned text could never sit flush, and a Dim::Text box came out
  // narrower than the text the renderer then drew into it.
  //
  // It defaults to 0 -- a caller who wants breathing room asks for padding.
  // Build with -DAFTERHOURS_DEFAULT_TEXT_INSET=5.f to restore the old value
  // everywhere; set this field for one app, or with_text_inset() for one
  // widget.
  Vector2Type text_inset = {AFTERHOURS_DEFAULT_TEXT_INSET,
                            AFTERHOURS_DEFAULT_TEXT_INSET};

  // Warn, do not resize, below this at 720p. 0 disables. Auto-fit's own
  // floor is separate and still clamps.
  float min_font_size_warn_720p = 0.f;

  // Auto-fit's floor, at runtime. 0 keeps the compile-time
  // AFTERHOURS_MIN_FONT_SIZE. With min_font_scales_with_ui_scale the
  // floor follows ui_scale and text_scale, so a zoomed interface doesn't
  // keep clamping auto-fit text to an unzoomed minimum -- the floor was
  // a device-pixel constant in a layout where everything around it
  // scaled. Off by default: turning it on moves auto-fit text that was
  // sitting on the floor, and that's an app's call to make.
  float min_font_size = 0.f;
  bool min_font_scales_with_ui_scale = false;
  // Paint the layout violations the log already warns about, as a red stripe
  // over the part of a child that runs past its parent's content box.
  //
  // This lives on the theme rather than beside AFTERHOURS_DEBUG_TEXT_OVERFLOW
  // because that one is a build flag: switching it on means recompiling the
  // app, which is no help when a layout looks 12px off in a build someone
  // else made. The solver's correction is plausible, so the only way anyone
  // found these was reading thousands of warnings by accident. A field can
  // ride a debug key, a theme scope, or a settings toggle. Off by default,
  // and off it draws nothing at all. Text that doesn't fit its own box is
  // still the compile-time flag's job; this is about a child and its parent.
  bool show_layout_violations = false;
  // ===== Overlay scrollbars =====
  // How long a ScrollbarVisibility::WhileActive bar stays at full strength
  // after the last scroll, and how long it then takes to leave. The hold is
  // the one that matters: too short and the bar blinks between the notches of
  // a slow wheel, which is worse than a bar that never leaves. A fade of zero
  // makes it disappear the moment the hold ends, which is a legitimate thing
  // to want and also what instant motion does on its own.
  float scrollbar_hold_seconds = 0.8f;
  float scrollbar_fade_seconds = 0.35f;

  // ===== Font configuration =====
  // Per-language font configuration
  std::map<translation::Language, FontConfig> language_fonts;

  FontSizing font_sizing;
  FontTiers font_tiers;

  // Get font config for a language
  const FontConfig &get_font_config(translation::Language lang) const {
    auto it = language_fonts.find(lang);
    if (it == language_fonts.end()) {
      log_warn("Theme missing font config for language: {}",
               magic_enum::enum_name(lang));
      // Return first available as fallback
      assert(!language_fonts.empty() &&
             "Theme must define at least one language font");
      return language_fonts.begin()->second;
    }
    return it->second;
  }

  // Get a font size scaled for the language's font
  float get_scaled_font_size(translation::Language lang,
                             float base_size) const {
    return base_size * get_font_config(lang).size_scale;
  }

  // Convenience: get font name for current language
  std::string get_font_name(translation::Language lang) const {
    return get_font_config(lang).font_name;
  }

  // Default constructor - uses a dark theme with good defaults
  Theme() = default;

  Color from_usage(Usage cu, bool disabled = false) const {
    if (!is_valid(cu)) {
      log_warn("You should not be fetching '{}' color usage from theme, "
               "UI library should handle this??",
               magic_enum::enum_name(cu));
    }
    Color color = color_ref(cu);
    return disabled ? disabled_variant(color) : color;
  }

  // The disabled look, shared by the theme and custom-colour paths.
  Color disabled_variant(Color color) const {
    Color muted = colors::mix(color, background, 1.0f - disabled_opacity);
    muted.a = static_cast<unsigned char>(color.a * disabled_opacity);
    // Desaturate 50% toward luminance so it reads grayed out, not just faded.
    float lum = 0.299f * muted.r + 0.587f * muted.g + 0.114f * muted.b;
    muted.r = static_cast<unsigned char>(muted.r * 0.5f + lum * 0.5f);
    muted.g = static_cast<unsigned char>(muted.g * 0.5f + lum * 0.5f);
    muted.b = static_cast<unsigned char>(muted.b * 0.5f + lum * 0.5f);
    return muted;
  }

  Color disabled_text_variant(Color color) const {
    return colors::darken(color, std::clamp(disabled_text_darken, 0.0f, 1.0f));
  }

  // Automatically pick the best font color for a given background usage
  // Uses the theme's font/darkfont and picks whichever has better contrast
  Color auto_font_for(Usage background_usage) const {
    Color bg = from_usage(background_usage);
    return colors::auto_text_color(bg, font, darkfont);
  }

  // Validate that the theme meets WCAG AA accessibility standards
  // Checks the text colors actually selected for the default surfaces
  bool validate_accessibility() const {
    return colors::meets_wcag_aa(auto_font_for(Usage::Background), background) &&
           colors::meets_wcag_aa(auto_font_for(Usage::Surface), surface) &&
           colors::meets_wcag_aa(font_muted, background) &&
           colors::meets_wcag_aa(font_muted, surface);
  }

  std::bitset<4> rounded_corners = std::bitset<4>().set();
  // A fraction of the short side, so it means a different number of pixels on
  // every element it lands on. Opt in with with_pill() when that is what
  // you want -- a pill, a circle -- and leave the default alone otherwise.
  float roundness = 0.f;
  // Pixels. Wins over roundness everywhere it is set, so a theme can pick one
  // radius instead of one that scales with whatever it lands on. This is the
  // default because the fraction is not safe as one: at 0.5 a full-screen
  // backdrop rounds by 180px without anyone asking for it.
  std::optional<float> corner_radius = 8.f;
  int segments = 8;       // Number of segments per rounded corner
  // Which curve every corner is. Radii stay per widget: a theme with four of
  // them would tangle every precedence rule and buy nothing.
  CornerCurve corner_curve = CornerCurve::Circular;

  // Deprecated: use font_sizing.get(Tier) instead
  // These are kept for backwards compatibility
  float font_size_sm() const {
    return font_sizing.get(FontSizing::Tier::Small);
  }
  float font_size_md() const {
    return font_sizing.get(FontSizing::Tier::Medium);
  }
  float font_size_lg() const {
    return font_sizing.get(FontSizing::Tier::Large);
  }
  float font_size_xl() const { return font_sizing.get(FontSizing::Tier::XL); }


  // The theme partway between two others, for a dark/light switch or a screen
  // that changes mood. Colours and metrics travel; the things that cannot --
  // fonts, highlight and activation modes, the on/off switches -- change at
  // the halfway point, because half a font is not a font. The ends are exact,
  // optional fields included.
  static Theme lerp(const Theme &a, const Theme &b, float t) {
    t = std::isfinite(t) ? std::clamp(t, 0.f, 1.f) : 0.f;
    if (t <= 0.f)
      return a;
    if (t >= 1.f)
      return b;
    Theme out = t < 0.5f ? a : b; // the discrete fields
    auto colour = [t](Color x, Color y) { return colors::mix(x, y, t); };
    auto num = [t](float x, float y) { return x + (y - x) * t; };
    out.font = colour(a.font, b.font);
    out.darkfont = colour(a.darkfont, b.darkfont);
    out.font_muted = colour(a.font_muted, b.font_muted);
    out.background = colour(a.background, b.background);
    out.surface = colour(a.surface, b.surface);
    out.primary = colour(a.primary, b.primary);
    out.secondary = colour(a.secondary, b.secondary);
    out.accent = colour(a.accent, b.accent);
    out.error = colour(a.error, b.error);
    out.success = colour(a.success, b.success);
    out.warning = colour(a.warning, b.warning);
    out.focus = colour(a.focus, b.focus);
    out.selection = colour(a.selection, b.selection);
    // Effective values, so a theme that derived its border and one that named
    // it meet in the middle instead of jumping when the optional appears.
    out.border = colour(a.control_border(), b.control_border());
    out.border_muted = colour(a.subtle_border(), b.subtle_border());
    out.surface_raised = colour(a.raised_surface(), b.raised_surface());
    out.panel_corner_radius = num(a.panel_corner_radius, b.panel_corner_radius);
    out.divider_min_hit_thickness =
        num(a.divider_min_hit_thickness, b.divider_min_hit_thickness);
    out.focus_ring_thickness = num(a.focus_ring_thickness, b.focus_ring_thickness);
    out.focus_ring_offset = num(a.focus_ring_offset, b.focus_ring_offset);
    out.press_scale = num(a.press_scale, b.press_scale);
    out.hover_motion_seconds = num(a.hover_motion_seconds, b.hover_motion_seconds);
    if (a.click_hysteresis_px || b.click_hysteresis_px)
      out.click_hysteresis_px =
          num(a.click_hysteresis_px.value_or(0.f),
              b.click_hysteresis_px.value_or(0.f));
    out.text_area_line_height_ratio =
        num(a.text_area_line_height_ratio, b.text_area_line_height_ratio);
    out.disabled_opacity = num(a.disabled_opacity, b.disabled_opacity);
    out.ui_scale = num(a.ui_scale, b.ui_scale);
    out.text_scale = num(a.text_scale, b.text_scale);
    out.text_inset = {num(a.text_inset.x, b.text_inset.x),
                      num(a.text_inset.y, b.text_inset.y)};
    out.min_font_size_warn_720p =
        num(a.min_font_size_warn_720p, b.min_font_size_warn_720p);
    // Sizes travel even though the face doesn't. Negative is FontSizing's
    // "interpolated" marker, which is exactly what these now are.
    out.font_sizing.small = -num(a.font_sizing.get(FontSizing::Tier::Small),
                                 b.font_sizing.get(FontSizing::Tier::Small));
    out.font_sizing.medium = -num(a.font_sizing.get(FontSizing::Tier::Medium),
                                  b.font_sizing.get(FontSizing::Tier::Medium));
    out.font_sizing.large = -num(a.font_sizing.get(FontSizing::Tier::Large),
                                 b.font_sizing.get(FontSizing::Tier::Large));
    out.font_sizing.xl = -num(a.font_sizing.get(FontSizing::Tier::XL),
                              b.font_sizing.get(FontSizing::Tier::XL));
    out.roundness = num(a.roundness, b.roundness);
    if (a.corner_radius && b.corner_radius)
      out.corner_radius = num(*a.corner_radius, *b.corner_radius);
    out.segments = static_cast<int>(std::lround(
        num(static_cast<float>(a.segments), static_cast<float>(b.segments))));
    return out;
  }

  // Builder pattern - use Theme::create() to start building
  class Builder;
  static Builder create();
};

// Theme builder for fluent API:
// auto theme = Theme::create()
//     .with_palette({.background = {25, 45, 75}, .primary = {85, 145, 215}})
//     .with_font("MyFont")
//     .with_font_sizing({.small = 14, .large = 32})
//     .with_corner_radius(8.f);
class Theme::Builder {
  Theme theme_;

public:
  // Color palette - all fields optional, missing ones auto-generated
  // Use alpha=0 to indicate "not set" (e.g., Color{25, 45, 75} is set,
  // Color{0,0,0,0} is not)
  struct Palette {
    Color background{0, 0, 0, 0};
    Color surface{0, 0, 0, 0};
    Color primary{0, 0, 0, 0};
    Color secondary{0, 0, 0, 0};
    Color accent{0, 0, 0, 0};
    Color error{0, 0, 0, 0};
    Color font{0, 0, 0, 0};
    Color darkfont{0, 0, 0, 0};
    Color font_muted{0, 0, 0, 0};
    Color focus{0, 0, 0, 0};

    bool has(const Color &c) const { return c.a > 0; }
  };

  Builder() = default;

  // Apply a color palette, auto-generating missing colors
  Builder &with_palette(const Palette &p) {
    // Apply explicitly set colors
    if (p.has(p.background))
      theme_.background = p.background;
    if (p.has(p.surface))
      theme_.surface = p.surface;
    if (p.has(p.primary))
      theme_.primary = p.primary;
    if (p.has(p.secondary))
      theme_.secondary = p.secondary;
    if (p.has(p.accent))
      theme_.accent = p.accent;
    if (p.has(p.error))
      theme_.error = p.error;
    if (p.has(p.font))
      theme_.font = p.font;
    if (p.has(p.darkfont))
      theme_.darkfont = p.darkfont;
    if (p.has(p.font_muted))
      theme_.font_muted = p.font_muted;
    if (p.has(p.focus))
      theme_.focus = p.focus;

    // Auto-generate missing colors from what we have
    // Surface from background (lighten 15%)
    if (!p.has(p.surface) && p.has(p.background)) {
      theme_.surface = colors::lighten(theme_.background, 0.15f);
    }

    // Secondary from surface (lighten 20%)
    if (!p.has(p.secondary)) {
      theme_.secondary = colors::lighten(theme_.surface, 0.20f);
    }

    // Error defaults to red
    if (!p.has(p.error)) {
      theme_.error = Color{180, 80, 80, 255};
    }

    // Font colors: auto-pick based on background luminance
    if (!p.has(p.font) && !p.has(p.darkfont)) {
      float bg_lum = colors::luminance(theme_.background);
      if (bg_lum < 0.5f) {
        // Dark background - light font, dark darkfont
        theme_.font = Color{235, 240, 245, 255};
        theme_.darkfont = theme_.background;
      } else {
        // Light background - dark font, light darkfont
        theme_.font = Color{30, 30, 30, 255};
        theme_.darkfont = Color{235, 240, 245, 255};
      }
    }

    // Font muted from font at 70% brightness to maintain WCAG AA 4.5:1 contrast
    if (!p.has(p.font_muted)) {
      theme_.font_muted = colors::darken(theme_.font, 0.3f);
    }

    // Focus defaults to font color
    if (!p.has(p.focus)) {
      theme_.focus = theme_.font;
    }

    return *this;
  }

  // Set font family name
  Builder &with_font(const std::string &font_name) {
    theme_.language_fonts[translation::Language::English] =
        FontConfig(font_name, 1.0f);
    return *this;
  }

  // Set font sizing
  Builder &with_font_sizing(FontSizing sizing) {
    sizing.finalize();
    theme_.font_sizing = sizing;
    return *this;
  }

  // Weight, tracking and leading per tier; see FontTiers.
  Builder &with_font_tiers(FontTiers tiers) {
    theme_.font_tiers = tiers;
    return *this;
  }

  // Auto-fit's floor, optionally following the zoom. See Theme fields.
  Builder &with_min_font_size(float px, bool scales_with_ui = false) {
    theme_.min_font_size = std::max(0.f, px);
    theme_.min_font_scales_with_ui_scale = scales_with_ui;
    return *this;
  }

  // Corner rounding, in pixels. Clears any fraction, since a theme setting
  // both would just be asking which one wins.
  Builder &with_corner_radius(float px) {
    theme_.corner_radius = px;
    theme_.roundness = 0.f;
    return *this;
  }
  // Corner rounding as a fraction of each widget's short side, where 1 is
  // a capsule. Clears any pixel radius for the same reason.
  Builder &with_roundness_fraction(float r) {
    theme_.roundness = r;
    theme_.corner_radius.reset();
    return *this;
  }
  [[deprecated("use with_corner_radius(px) or with_roundness_fraction(r)")]]
  Builder &with_roundness(float r) { return with_roundness_fraction(r); }

  // Tooltip paint for the whole theme. Fields left unset keep resolving
  // the way they did before TooltipStyle existed.
  Builder &with_tooltip_style(const TooltipStyle &style) {
    theme_.tooltip_style = style;
    return *this;
  }

  // Set corner segments
  Builder &with_corner_curve(CornerCurve curve) {
    theme_.corner_curve = curve;
    return *this;
  }

  Builder &with_segments(int s) {
    theme_.segments = s;
    return *this;
  }

  // Set any color by usage
  Builder &with_color(Theme::Usage usage, const Color &c) {
    theme_.set_color(usage, c);
    return *this;
  }

  // Set disabled element opacity (0.0 = invisible, 1.0 = fully opaque)
  Builder &with_disabled_opacity(float opacity) {
    theme_.disabled_opacity = std::clamp(opacity, 0.0f, 1.0f);
    return *this;
  }
  Builder &with_disabled_text_darken(float factor) {
    theme_.disabled_text_darken = std::clamp(factor, 0.0f, 1.0f);
    return *this;
  }

  // Set UI scale (zoom level). 1.0 = 100%, 1.5 = 150%.
  // Only affects Adaptive scaling mode. Clamped to [0.5, 3.0].
  Builder &with_ui_scale(float scale) {
    theme_.ui_scale = std::clamp(scale, 0.5f, 3.0f);
    return *this;
  }

  Builder &with_text_scale(float scale) {
    theme_.text_scale = std::clamp(scale, 0.5f, 3.0f);
    return *this;
  }

  // Implicit conversion to Theme
  operator Theme() const { return theme_; }

  // Explicit build method
  Theme build() const { return theme_; }
};

inline Theme::Builder Theme::create() { return Builder(); }

namespace imm {

// Singleton for managing global theme defaults.
//
// Two slots, because these are different lifetimes and conflating them meant a
// screen that set a theme changed every screen rendered after it:
//   app_default -- what the app configured at startup. Persists.
//   theme       -- what is in effect this frame. Reset from app_default at the
//                  top of every frame, so a per-screen theme dies with the
//                  frame instead of leaking forward.
// Everything that resolves a colour or a metric reads `theme`.
struct ThemeDefaults {
  Theme theme;
  Theme app_default;

  // Called once per frame before any UI is built.
  void begin_frame() { theme = app_default; }

  ThemeDefaults() = default;

  // Singleton pattern
  static ThemeDefaults &get() {
    static ThemeDefaults instance;
    return instance;
  }

  // Delete copy constructor and assignment operator
  ThemeDefaults(const ThemeDefaults &) = delete;
  ThemeDefaults &operator=(const ThemeDefaults &) = delete;

  // Configuring the app writes both slots: it takes effect now and survives
  // begin_frame. For a theme that should only last the current frame, use
  // UIContext::set_theme instead.
  ThemeDefaults &set_theme_color(Theme::Usage usage, const Color &color) {
    theme.set_color(usage, color);
    app_default.set_color(usage, color);
    return *this;
  }

  // Set the entire theme at once
  ThemeDefaults &set_theme(const Theme &new_theme) {
    theme = new_theme;
    app_default = new_theme;
    return *this;
  }

  ThemeDefaults &set_click_activation_mode(ClickActivationMode mode) {
    theme.click_activation_mode = mode;
    app_default.click_activation_mode = mode;
    return *this;
  }

  ThemeDefaults &set_highlight_mode(HighlightMode mode) {
    theme.highlight_mode = mode;
    app_default.highlight_mode = mode;
    return *this;
  }

  Theme get_theme() const { return theme; }

  // Validate that the current theme meets WCAG AA accessibility standards.
  // Returns true if the theme passes, false otherwise.
  // This is an optional utility - not enforced automatically.
  bool validate_theme_accessibility() const {
    bool valid = theme.validate_accessibility();
    if (!valid) {
      log_warn("Theme does not meet WCAG AA contrast requirements. "
               "Consider adjusting font/background colors for better "
               "accessibility.");
    }
    return valid;
  }
};

} // namespace imm

// ============================================================================
// Backwards compatibility aliases - remove after migration
// ============================================================================

// ThemePalette was moved inside Theme::Builder as Theme::Builder::Palette
using ThemePalette = Theme::Builder::Palette;

// Legacy Theme constructors - use Theme::create() builder instead
// 7-arg: Theme(font, darkfont, background, primary, secondary, accent, error)
inline Theme make_theme(Color f, Color df, Color bg, Color p, Color s, Color a,
                        Color e) {
  return Theme::create()
      .with_palette({.background = bg,
                     .primary = p,
                     .secondary = s,
                     .accent = a,
                     .error = e,
                     .font = f,
                     .darkfont = df})
      .build();
}

// 9-arg: Theme(font, darkfont, font_muted, background, surface, primary,
// secondary, accent, error)
inline Theme make_theme(Color f, Color df, Color fm, Color bg, Color surf,
                        Color p, Color s, Color a, Color e) {
  return Theme::create()
      .with_palette({.background = bg,
                     .surface = surf,
                     .primary = p,
                     .secondary = s,
                     .accent = a,
                     .error = e,
                     .font = f,
                     .darkfont = df,
                     .font_muted = fm})
      .build();
}

} // namespace ui

} // namespace afterhours

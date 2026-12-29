#pragma once

#include <any>
#include <cmath>
#include <bitset>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

#include "../../warn_once.h"
#include "../autolayout.h"
#include "../color.h"
#include "../texture_manager.h"
#include "accessibility.h"
#include "components.h"
#include "extension.h"
#include "inline_objects.h"
#include "overlay.h"
#include "text_unit_motion.h"
#include "render_primitives.h"
#include "rounded_corners.h"
#include "styling_defaults.h"
#include "theme.h"

namespace afterhours {

namespace ui {

namespace imm {

struct TextureConfig {
  texture_manager::Texture texture;
  texture_manager::HasTexture::Alignment alignment =
      texture_manager::HasTexture::Alignment::None;
};

// TODO: Consider splitting ComponentConfig into concept-constrained configs per
// component type. Example: TextInputConfig concept would only expose methods
// relevant to text inputs (with_mask_char, with_max_length, etc.) while hiding
// irrelevant ones (with_dropdown_options). This would:
// - Make the API more discoverable for each component
// - Catch misconfigurations at compile time
// - Make it obvious which components need new features when adding them
// See: https://en.cppreference.com/w/cpp/language/constraints

// Defined beside the components that carry them, in render_primitives.h.
using afterhours::ui::GradientFill;
using afterhours::ui::LineStroke;
using afterhours::ui::PathPaint;
enum struct ButtonVariant { Filled, Outline, Ghost };

// The full slider keyboard: Shift+arrow, Page Up/Down, Home and End.
// Steps are fractions of the track, because that is what a slider here
// holds -- there is no ranged slider in the library, and a caller mapping
// 0..1 onto 20..80 gets 20 from Home and 80 from End. `step` is what a
// plain arrow already did before any of this existed, Shift multiplies
// it by ten, and a page is a tenth of the track however small the step is.
struct SliderKeys {
  float step = 0.01f;
  float page = 0.10f;
};

struct SliderStyle {
  std::optional<Color> track;
  std::optional<Color> fill;
  std::optional<Color> handle;
  Size handle_size = pixels(16.f);
  Size track_thickness = pixels(8.f);
};
enum struct IconPosition { Left, Right, Center };
// Drawn-indicator styles, in the shape SliderStyle already established: the
// dimensions and colours of the piece the library draws itself, with every
// default equal to what the widget hardcoded. They deliberately don't carry
// a ComponentConfig per part. A ring that could take a tooltip, a drag
// policy and a tab index would freeze today's entity tree into public API,
// and nobody forked radio_group for its tooltip -- they forked it for the
// ring. Sizes are pixels at build time, like the constants they replace and
// like DisclosureConfig::chevron_size; a screen that scales computes them.
//
// Colours are optional because the theme already answers them, and a style
// that only wants a bigger ring shouldn't have to restate the palette.
struct RadioStyle {
  float ring_size = 24.f;
  float dot_size = 14.f;
  float border_width = 2.f;
  float label_gap = 10.f;
  float label_width = 150.f;
  // The dash inside an unselected ring carries state without colour, so it
  // stays on unless a screen has another way to say it.
  bool show_dash = true;
  std::optional<Color> ring;
  std::optional<Color> ring_selected;
  std::optional<Color> dot;
  std::optional<Color> dash;
  std::optional<Color> ring_background;
};

struct ToggleStyle {
  // Two screens named the dimensions differently, and both spellings are
  // in use, so each dimension accepts either and the accessors answer
  // once. Unset keeps 52x28 with a 4px inset.
  std::optional<float> track_w;
  std::optional<float> track_width;
  std::optional<float> track_h;
  std::optional<float> track_height;
  std::optional<float> pad;
  std::optional<float> padding;
  // Unset fits the knob to the track, which is what keeps the capsule's ends
  // and the knob concentric.
  std::optional<float> knob_size;
  std::optional<Color> track_on;
  std::optional<Color> track_off;
  std::optional<Color> knob_on;
  std::optional<Color> knob_off;
  std::optional<Color> knob;
  std::optional<Color> knob_border;

  float width() const { return track_width.value_or(track_w.value_or(52.f)); }
  float height() const {
    return track_height.value_or(track_h.value_or(28.f));
  }
  float inset() const { return padding.value_or(pad.value_or(4.f)); }
  std::optional<Color> knob_color(bool on) const {
    const auto own = on ? knob_on : knob_off;
    return own.has_value() ? own : knob;
  }
};

// The checkbox's check is already drawn strokes rather than a glyph. This is
// how big and how heavy those strokes are; a text indicator still wins when
// the caller sets one, because that was an explicit choice of glyph.
struct CheckboxMarkStyle {
  float size_fraction = 0.5f; // Of the indicator's shorter side
  std::optional<float> thickness;
  std::optional<Color> color;
};

// A chevron drawn as strokes, for the dropdown indicator that is otherwise
// the literal text " v". Opt-in: the text spelling is in baselines
// everywhere, and swapping it under callers isn't this change to make.
struct ChevronStyle {
  float size = 14.f;
  float thickness = 2.f;
  std::optional<Color> color;
  float inset = 10.f; // Inside the trigger's padding, which layout owns
};

// A composite's children, named under it: "quality" + "radio_ring_1" gives
// "quality/radio_ring_1". No prefix gives the bare part name, which is what
// every existing e2e already looks up.
inline std::string debug_part_name(std::string_view prefix,
                                   std::string_view part) {
  if (prefix.empty())
    return std::string(part);
  return std::string(prefix) + "/" + std::string(part);
}

// How a progress widget moves its displayed value. Plain data on purpose:
// config is a leaf, so the tween itself lives with the widget. Carried as an
// extension rather than a field, because ComponentConfig is already large
// and only two widgets read this.
struct ValueMotion {
  float seconds = 0.3f;       // determinate tween, the smooth spring's pace
  bool indeterminate = false; // sweep instead of showing the value
  float period = 1.0f;        // one indeterminate sweep, DelayedBusy's pace
};

// Interaction feedback for one widget, turned into motion rules by the
// ui_motion bridge. Extensions rather than fields, and plain data, because
// config is a leaf and already large.
struct PressScale {
  float scale = 1.f;
};
struct HoverMotion {
  float seconds = 0.15f;
};

// What a virtual_list shows when it has no rows. The callback builds into
// the slot the list gives it, so an empty state can be a message and a
// button rather than only a string.
struct EmptyState {
  std::function<void(Entity &)> build;
};
// How a split pane travels to a ratio the code set. A drag is never routed
// through it. Extensions, both of them: ComponentConfig is already large
// and one widget reads each.
struct RatioMotion {
  float seconds = 0.3f;
};
enum struct SegmentedSizing { Equal, Hug };

// A segmented_control's track and segments. No disabled colours: a disabled
// segment already dims through the theme, and a stated colour would be
// dimmed a second time (gap #663 is where that gets settled).
struct SegmentedStyle {
  std::optional<Color> track;           // theme.secondary
  std::optional<Color> selection;       // theme.surface
  std::optional<Color> selected_text;   // theme.font
  std::optional<Color> unselected_text; // theme.font_muted
  SegmentedSizing sizing = SegmentedSizing::Equal;
  // Space each side of a label, unscaled pixels. Unset keeps the theme text
  // inset for Equal and means 10 for Hug, where it is the whole point.
  std::optional<float> segment_padding;
  // Pack lines that fit, with a track following each one. Wrapping needs a
  // width: a pixels() or screen-percent size (or max width) packs on the
  // first frame, percent()/expand() packs from the second, against the
  // width layout resolved, and children() without a max width does not wrap
  // at all. The size's height means one line's track.
  bool wrap = false;
  Size line_gap = pixels(4.f);
  Size segment_gap = pixels(0.f);
  std::vector<size_t> disabled_segments;
};
// Where a text field puts its caret when the host replaces the bound string
// between frames. The two hosts want opposite things and the field can't tell
// them apart: per-frame normalization (uppercase, digits-only) rewrites the
// text the user is in the middle of, so the caret must stay put; a host that
// rebinds a whole draft -- a quote, a completion, a letter typed before the
// field had focus -- expects typing to continue at its end. Keep is the
// default because it's what normalization has always relied on.
enum struct CaretOnReplace { Keep, End };
// A drawn icon, told everything a texture icon would have been told by its
// tint: where it landed, what colour the label beside it resolved to, and
// what state the control is in. State is the control's, not the icon
// child's -- an icon that could not see hover would be the one part of the
// button that never reacts.
struct IconDrawContext {
  RectangleType rect;
  Color color;
  bool hovered = false;
  bool pressed = false;
  bool disabled = false;
  bool focused = false;
  float scale = 1.f;
};
using IconDrawFn = std::function<void(const IconDrawContext &)>;
/// Trailing text for a labelled row or button: a count, a shortcut, a
/// price, a best time. The label takes the space that is left and truncates
/// first, so the meta keeps its full measured width and the two never
/// overlap. Colour unset means the theme's muted font; the meta shares the
/// label's face and size.
struct LabelMeta {
  std::string text;
  float gap = 16.f;
  std::optional<Color> color;
  bool operator==(const LabelMeta &) const = default;
};

struct ComponentConfig {
  static constexpr size_t VIRTUAL_LIST_OVERSCAN_DEFAULT = 4;
  ComponentSize size = ComponentSize(pixels(default_component_size.x),
                                     pixels(default_component_size.y), true);

  // Clamps on the computed size. Dim::None (default) = no constraint.
  // Pixels/Percent/ScreenPercent/Design/NativePixels/Text only;
  // Children/Expand are ignored.
  Size min_width;
  Size max_width;
  Size min_height;
  Size max_height;

  Padding padding;
  bool padding_is_default = false;
  bool padding_explicitly_set = false;
  Margin margin;
  std::string label;
  bool is_absolute = false;
  FlexDirection flex_direction = FlexDirection::Column;
  JustifyContent justify_content = JustifyContent::FlexStart;
  AlignItems align_items = AlignItems::FlexStart;
  SelfAlign self_align = SelfAlign::Auto;
  FlexWrap flex_wrap = FlexWrap::NoWrap;
  bool debug_wrap = false;
  bool flex_direction_is_explicit = false;
  Size flex_gap = pixels(0.0f); // Spacing between children (CSS gap)
  bool clip_children = false;   // Enable scissor clipping for children
  bool rotated_clip = false;
  std::optional<ClipPath> clip_path;
  bool draggable_children =
      false; // Enable drag-and-drop reordering of children
  // A press-drag-release on this element itself (HasDragListener), not
  // reordering: see with_draggable().
  bool drag_listener = false;
  std::function<void(Entity &)> on_drag;
  std::optional<float> drag_threshold_px;
  std::string drag_group_id;
  // Unset takes drops from every group; see HasDragGroup.
  std::optional<std::vector<std::string>> drag_accept_from;
  std::optional<DragMotion> drag_motion;
  bool draggable_tabs = false; // tab_container only

  // Per-component scaling mode override.
  // If set, overrides the screen/app-level scaling mode for this component.
  std::optional<ScalingMode> scaling_mode;

  // Overflow behavior per axis (Visible = default, Hidden = clip, Scroll = clip
  // + scroll)
  Overflow overflow_x = Overflow::Visible;
  Overflow overflow_y = Overflow::Visible;
  bool scrollbar_gutter = false;
  std::optional<ScrollbarStyle> scrollbar_style;
  std::optional<std::vector<ScrollMark>> scroll_marks;
  // Unset means the config has no opinion, which matters more here than it
  // usually does: an app that reaches into HasScrollView and sets the timing
  // itself shouldn't have next frame's rebuild quietly put it back.
  std::optional<ScrollbarVisibility> scrollbar_visibility;
  ScrollOptions scroll_options;

  // Background color settings
  Theme::Usage color_usage = Theme::Usage::Default;
  std::optional<Color> custom_color;
  std::optional<Color> hover_color; // Per-component hover background override
  std::optional<Color> pressed_color;
  std::optional<bool> skip_hover_override;
  // How far the background fill sits inside the widget rect, one Size a
  // side. Unset means the fill is the widget rect.
  std::optional<Padding> bg_inset;
  // Text color settings (explicit override)
  Theme::Usage text_color_usage = Theme::Usage::Default;
  std::optional<Color> custom_text_color;
  std::optional<Color> disabled_background;
  std::optional<Color> disabled_text_color;

  // When enabled, text color is automatically selected for best contrast
  // against the background color (uses auto_text_color).
  // Default: true (ensures accessible text on any background)
  bool auto_text_color = true;

  std::optional<TextureConfig> texture_config;
  std::optional<Color> image_tint;
  std::optional<texture_manager::HasTexture::Alignment> image_alignment;
  std::optional<int> image_filter; // TODO: replace int filter values with a TextureFilter enum.
  std::optional<std::bitset<4>> rounded_corners;
  bool consumes_directional_input = false;
  std::optional<float> roundness;     // If unset, uses theme.roundness
  std::optional<float> corner_radius; // Pixels; wins over roundness when set
  std::optional<CornerRadii> corner_radii;
  std::optional<CornerCurve> corner_curve;
  std::optional<int> segments;        // If unset, uses theme.segments

  // TODO should everything be inheritable?
  // inheritable options
  TextAlignment label_alignment = TextAlignment::None;
  TextOverflow text_overflow = TextOverflow::Clip;
  std::optional<float> letter_spacing;
  // Tracking in ems, and digits on a shared cell (text_advance.h).
  // Optional so an override can say 0em, or turn tabular back off.
  std::optional<float> letter_spacing_em;
  std::optional<bool> tabular_numbers;
  // Per-side space between this label and its own box, overriding
  // Theme::text_inset. Unset means the theme's value.
  std::optional<Vector2Type> text_inset;
  float text_x_offset = 0.f;
  float text_y_offset = 0.f;
  std::optional<CursorType> cursor_type; // Cursor to show on hover
  bool skip_when_tabbing = false;
  bool focus_scope = false;
  bool focus_group = false;
  std::optional<float> focus_ring_offset;
  // Per-component ring thickness, overriding Theme::focus_ring_thickness.
  // Unset means the theme's value; 0 opts this component out of the ring.
  std::optional<float> focus_ring_thickness;
  // Per-component dotted ring, overriding Theme::focus_ring_dotted.
  std::optional<bool> focus_ring_dotted;
  std::optional<FocusRingStyle> focus_ring_style;
  bool ignore_pointer_events = false; // invisible to hit-testing
  // Per-side padding on the hit box only, drawn size untouched. Unset is no
  // expansion, which is not the same as an expansion of nothing a preset
  // asked for and a caller then has to be able to override back.
  std::optional<Vector2Type> hit_expand;
  bool inert = false;
  bool draw_only = false;
  bool takes_focus = true;
  bool hoverable = false;
  // User data, not localizable copy: the pseudo-locale stress leaves this
  // label (and this component's RTL mirroring) alone.
  bool pseudo_locale_exempt = false;
  bool skip_grid_snap = false;
  bool disabled = false;
  bool hidden = false;
  bool select_on_focus = false;

  ClickActivationMode click_activation = ClickActivationMode::Default;

  // ui modifiers
  float opacity = 1.0f;
  float scale = 1.0f; // Visual scale applied after layout (smooth animations)
  float scale_x = 1.0f; // Per-axis, multiplied by scale
  float scale_y = 1.0f;
  float skew_x = 0.0f;
  float skew_y = 0.0f;
  float rotate_x = 0.0f;
  float rotate_y = 0.0f;
  float perspective = 0.0f;
  std::optional<ClipInset> clip_inset;
  float rotation = 0.0f;
  std::optional<PerspectiveTransform> perspective_record;
  Size translate_x = pixels(0.0f);
  Size translate_y = pixels(0.0f);
  // Which point of the parent's content box (x,y) is measured from; see
  // AbsoluteAnchor for how the offsets read on each axis.
  AbsoluteAnchor absolute_anchor = AbsoluteAnchor::LeadingTop;

  AccessibleConfig accessible;

  // debugs
  std::string debug_name = "";
  // Names this composite's children under it, so two radio groups on one
  // screen stop both owning "radio_ring_1". Empty keeps the bare part
  // names. It's separate from debug_name on purpose: deriving it would
  // rename children for every caller who already named a widget.
  std::string debug_name_prefix;
  int render_layer = 0;
  // Layers above the parent, resolved in apply_render_layer where the parent
  // is known. An absolute number cannot say "above whatever contains me".
  int render_layer_offset = 0;
  int order = 0;
  std::optional<WorldAnchor> world_anchor;

  // Custom-draw callbacks (see HasOnDraw): bg draws behind the widget's fill,
  // fg on top of all its primitives, both receiving the widget's final rect.
  // Focus-scoped shortcuts (see ui::HasShortcuts): handlers that fire when
  // this element or a descendant holds focus and the bound action is
  // pressed. Copied onto the entity by apply_flags each frame.
  std::vector<ShortcutBinding> shortcuts;
  std::string tooltip_text;
  float tooltip_delay = 0.5f;
  overlay::Placement tooltip_placement = overlay::Placement::Below;
  std::optional<Size> tooltip_font_size;
  float tooltip_padding = 8.f;
  float tooltip_gap = 4.f;
  // This widget's tooltip paint, over Theme::tooltip_style field by field.
  // Unset is the common case and costs the theme nothing.
  std::optional<TooltipStyle> tooltip_style;
  RenderPrimitive::DrawCallback on_draw_bg;
  RenderPrimitive::DrawCallback on_draw_fg;
  RenderPrimitive::CustomDrawFn on_draw_over;
  using OnSubmitFn = std::function<void(std::string_view)>;
  OnSubmitFn on_submit;
  std::optional<GradientFill> gradient;
  std::vector<LineStroke> lines;
  std::vector<PathPaint> paths;

  std::string font_name = UIComponent::UNSET_FONT;
  colors::FontWeight font_weight = colors::FontWeight::Regular;
  std::vector<TextSpan> styled_label; // multi-color runs (see with_styled_label)
  bool rich_label = false; // label carries [kind:name] tokens
  std::optional<LabelMeta> label_meta;
  Size font_size = TypographyScale::base();
  // Auto-fit is opt-in via with_autofit(); the type scale is the default.
  bool font_size_explicitly_set = true;
  // Distinguishes "still the library default" from "the caller chose a size",
  // which font_size_explicitly_set can no longer say now that it starts true.
  bool font_size_is_default = true;
  bool is_internal = false;

  // Shadow configuration
  std::optional<Shadow> shadow_config;

  std::optional<Glow> glow_config;

  // Border configuration
  std::optional<Border> border_config;

  // Bevel border configuration
  std::optional<BevelBorder> bevel_config;

  // Edges for the hover and pressed states (see StateEdges). Behind a
  // pointer because four full borders and bevels inline measured 304 bytes,
  // and this config is copied for every widget every frame to carry a
  // decoration almost none of them have. Const, with builders cloning on
  // write, so a copied config can't mutate the original's edges.
  std::shared_ptr<const StateEdges> state_edges;

  // Text stroke/outline configuration
  std::optional<TextStroke> text_stroke_config;

  // Text drop shadow configuration
  std::optional<TextShadow> text_shadow_config;

  // Display-type effects, as one config. Optional so apply_overrides can
  // tell "not set" from "set to no effects".
  std::optional<TextEffects> text_effects_config;

  // Text input: what to display instead of the real text (for passwords).
  // One grapheme cluster of UTF-8, because the mask people actually want
  // is a bullet and a char cannot hold one.
  std::optional<std::string> mask_char;

  // Text input/area: most codepoints the field will accept by typing or
  // paste, 0 for unlimited. Unset keeps the widget's own default (256 for
  // a field, unlimited for an area).
  std::optional<size_t> max_length;

  // Text input: readonly mode (focusable, selectable, but not editable)
  bool text_readonly = false;

  bool text_selectable = false;

  // Text input: clipboard operations this field refuses. All allowed by
  // default; masking a field does not change them.
  bool text_copy_disabled = false;
  bool text_cut_disabled = false;
  bool text_paste_disabled = false;

  // Text input: Escape blurs the field. Off lets the app use Escape for
  // its own overlay (slash menu, autocomplete) without losing the caret.
  bool text_escape_blurs = true;

  // Text input: caret placement when the host replaces the bound string.
  CaretOnReplace text_caret_on_replace = CaretOnReplace::Keep;

  // Text input: hint shown while the bound string is empty.
  std::string placeholder;
  // Hint ink override; unset keeps theme.font_muted on both text widgets.
  std::optional<Color> placeholder_color;
  // Caret and selection ink for one field; unset keeps the theme's.
  std::optional<Color> text_caret_color;
  std::optional<float> text_caret_width;
  std::optional<Color> text_selection_color;
  // This field's focused border, over the theme's. Unset is the theme.
  std::optional<TextFocusBorder> text_focus_border;

  std::optional<std::string> checkbox_checked_indicator;
  std::optional<std::string> checkbox_unchecked_indicator;

  std::optional<SliderStyle> slider_style;
  std::optional<ToggleStyle> toggle_style;
  std::optional<SegmentedStyle> segmented_style;
  // Unset keeps the long-standing arrows-only behaviour.
  std::optional<SliderKeys> slider_keys;
  std::optional<RadioStyle> radio_style;
  std::optional<CheckboxMarkStyle> checkbox_mark_style;
  std::optional<ChevronStyle> dropdown_chevron;

  // Glyphs on a toggle_switch track. Unset draws nothing.
  std::optional<std::string> toggle_on_indicator;
  std::optional<std::string> toggle_off_indicator;

  // A dropdown draws its triangle unless a caller asks for text here.
  // Setting either indicator -- with_dropdown_indicators(" v", " ^") is
  // the old look, ("", "") is no indicator at all -- puts the string back
  // in the label and gives the whole trigger back to the text.
  static constexpr const char *DEFAULT_DROPDOWN_CLOSED = " v";
  static constexpr const char *DEFAULT_DROPDOWN_OPEN = " ^";
  std::optional<std::string> dropdown_open_indicator;
  std::optional<std::string> dropdown_closed_indicator;
  // Rows an open dropdown tray shows before it scrolls. 0 is uncapped,
  // which is what every dropdown did before this existed: twenty options
  // took twenty rows of screen if the screen had them.
  size_t dropdown_max_visible_rows = 0;
  // Width of a dropdown's label child. Unset keeps the old even split with
  // the trigger; set, the trigger takes whatever the label leaves.
  std::optional<Size> dropdown_label_width;

  // The widget animates its own state changes (a dropdown tray's presence,
  // a tab indicator's glide, and so on). Off by default: the capability
  // lands first, and flipping what twenty vendoring projects see is its own
  // reviewed change.
  bool widget_motion = false;

  // A toggle_switch whose whole row is the target: at least 44px tall, the
  // track sized in h720 units, and the track lightened while the row is
  // hovered. Separate from widget_motion, because a bigger hit target is
  // not an animation.
  bool toggle_row_target = false;

  // A slider thumb of this size whatever the track width is, with the row
  // standing at least 44px tall for the drag. Unset keeps the old handle,
  // which is a quarter of the track and compresses as the track narrows.
  std::optional<Size> slider_fixed_thumb;

  // Text area (multiline) configuration
  std::optional<Size> text_area_line_height; // Line height (default: 20px)
  bool text_area_word_wrap = true;           // Enable word wrapping
  size_t text_area_max_lines = 0;            // Max lines (0 = unlimited)
  bool text_area_auto_grow = false;          // Height follows the content
  bool text_area_submit_on_enter = false;    // Enter submits, Shift+Enter breaks
  bool text_area_single_line = false;        // One row: Enter submits
  bool text_multiline = false;               // text_field draws a text_area
  size_t virtual_list_overscan = VIRTUAL_LIST_OVERSCAN_DEFAULT;

  // Button variant configuration
  ButtonVariant button_variant = ButtonVariant::Filled;

  // Icon configuration for icon+text buttons
  std::optional<texture_manager::Texture> icon_texture;
  std::optional<texture_manager::Rectangle> icon_source_rect;
  IconPosition icon_position = IconPosition::Left;
  std::optional<ComponentSize> icon_size;
  // The vector spelling of with_icon: no atlas cell, no glyph the face may
  // not have. Mutually exclusive in spirit with icon_texture; if both are
  // set the drawn icon wins, since it is the one somebody wrote code for.
  IconDrawFn icon_draw;

  // Nine-slice border configuration
  std::optional<NineSliceBorder> nine_slice_config;

  std::vector<std::any> extensions;
  std::optional<TextUnitMotion> unit_motion;
  float blur = 0.f;
  std::optional<BackdropBlur> backdrop_blur;
  graphics::ShaderType *shader = nullptr;
  std::shared_ptr<const ElementShader> element_shader;
  std::optional<blend::Mode> blend_mode;
  float origin_x = 0.5f;
  float origin_y = 0.5f;

  ComponentConfig() = default;

  // Implicit on purpose: button(ctx, mk(e), "Click Me"). Both overloads are
  // needed — const char* -> string_view -> ComponentConfig would be two
  // user-defined conversions, which is not implicit.
  // NOLINTNEXTLINE(google-explicit-constructor)
  ComponentConfig(const char *lbl) : label(lbl) {}
  // NOLINTNEXTLINE(google-explicit-constructor)
  ComponentConfig(std::string_view lbl) : label(lbl) {}

  ComponentConfig &with_label(const std::string &lbl) {
    label = lbl;
    rich_label = false;
    return *this;
  }
  ComponentConfig &with_size(const ComponentSize &sz) {
    size = sz;
    return *this;
  }
  // Per-axis on purpose: you rarely clamp both, and a pair would need a
  // placeholder in the unused slot.
  ComponentConfig &with_min_width(Size s) {
    min_width = s;
    return *this;
  }
  ComponentConfig &with_max_width(Size s) {
    max_width = s;
    return *this;
  }
  ComponentConfig &with_min_height(Size s) {
    min_height = s;
    return *this;
  }
  ComponentConfig &with_max_height(Size s) {
    max_height = s;
    return *this;
  }
  // Size in 720p reference coordinates (w1280 for width, h720 for height).
  // Each axis follows its own screen dimension, so the box changes shape with
  // the aspect ratio; with_design_size is the letterboxed spelling.
  ComponentConfig &with_720p_size(float w, float h) {
    return with_size(ComponentSize{w1280(w), h720(h)});
  }
  // Size in 1280x720 design units, one uniform scale on both axes.
  ComponentConfig &with_design_size(float w, float h) {
    return with_size(design_xy(w, h));
  }
  ComponentConfig &with_padding(const Padding &padding_) {
    padding = padding_;
    padding_is_default = false;
    padding_explicitly_set = true;
    return *this;
  }
  ComponentConfig &with_margin(const Margin &margin_) {
    margin = margin_;
    return *this;
  }
  ComponentConfig &with_margin(Spacing spacing) {
    auto gap_size = spacing_to_size(spacing);
    margin = Margin{.top = gap_size,
                    .bottom = gap_size,
                    .left = gap_size,
                    .right = gap_size};
    return *this;
  }
  ComponentConfig &with_padding(Spacing spacing) {
    padding_is_default = false;
    padding_explicitly_set = true;
    auto gap_size = spacing_to_size(spacing);
    padding = Padding{.top = gap_size,
                      .left = gap_size,
                      .bottom = gap_size,
                      .right = gap_size};
    return *this;
  }
  // Float overload for backwards compatibility
  ComponentConfig &with_border(Color color, float thickness = 2.0f,
                               BorderStyle style = BorderStyle::Solid) {
    border_config = Border::all(color, pixels(thickness), style);
    return *this;
  }
  // Size overload for resolution-scaled border thickness
  ComponentConfig &with_border(Color color, Size thickness,
                               BorderStyle style = BorderStyle::Solid) {
    border_config = Border::all(color, thickness, style);
    return *this;
  }
  // A stated on/off pattern, drawn as one run around the rounded outline:
  // with_border(c, pixels(1), BorderDashPattern{{3, 3}}).
  ComponentConfig &with_border(Color color, Size thickness,
                               BorderDashPattern dash) {
    border_config = Border::all(color, thickness, dash);
    return *this;
  }
  ComponentConfig &with_border(Color color, float thickness,
                               BorderDashPattern dash) {
    return with_border(color, pixels(thickness), dash);
  }
  // Per-side border methods
  // For composites: the caller's edge belongs on the outer panel, not on
  // every child that inherits from the same config.
  ComponentConfig &without_border() {
    border_config.reset();
    return *this;
  }

  ComponentConfig &with_border_top(Color color, Size thickness = pixels(1.0f),
                                   BorderStyle style = BorderStyle::Solid) {
    if (!border_config.has_value())
      border_config = Border{};
    border_config->top = BorderSide{color, thickness, style};
    return *this;
  }
  ComponentConfig &with_border_top(Color color, Size thickness,
                                     BorderDashPattern dash) {
    if (!border_config.has_value())
      border_config = Border{};
    border_config->top = BorderSide{color, thickness, BorderStyle::Dashed, dash};
    return *this;
  }
  ComponentConfig &with_border_right(Color color, Size thickness = pixels(1.0f),
                                     BorderStyle style = BorderStyle::Solid) {
    if (!border_config.has_value())
      border_config = Border{};
    border_config->right = BorderSide{color, thickness, style};
    return *this;
  }
  ComponentConfig &with_border_right(Color color, Size thickness,
                                     BorderDashPattern dash) {
    if (!border_config.has_value())
      border_config = Border{};
    border_config->right = BorderSide{color, thickness, BorderStyle::Dashed, dash};
    return *this;
  }
  ComponentConfig &with_border_bottom(Color color,
                                      Size thickness = pixels(1.0f),
                                      BorderStyle style = BorderStyle::Solid) {
    if (!border_config.has_value())
      border_config = Border{};
    border_config->bottom = BorderSide{color, thickness, style};
    return *this;
  }
  ComponentConfig &with_border_bottom(Color color, Size thickness,
                                     BorderDashPattern dash) {
    if (!border_config.has_value())
      border_config = Border{};
    border_config->bottom = BorderSide{color, thickness, BorderStyle::Dashed, dash};
    return *this;
  }
  ComponentConfig &with_border_left(Color color, Size thickness = pixels(1.0f),
                                    BorderStyle style = BorderStyle::Solid) {
    if (!border_config.has_value())
      border_config = Border{};
    border_config->left = BorderSide{color, thickness, style};
    return *this;
  }
  ComponentConfig &with_border_left(Color color, Size thickness,
                                     BorderDashPattern dash) {
    if (!border_config.has_value())
      border_config = Border{};
    border_config->left = BorderSide{color, thickness, BorderStyle::Dashed, dash};
    return *this;
  }
  ComponentConfig &with_bevel(const BevelBorder &bevel) {
    bevel_config = bevel;
    return *this;
  }
  ComponentConfig &with_bevel(BevelStyle style,
                              Color light = Color{255, 255, 255, 255},
                              Color dark = Color{128, 128, 128, 255},
                              float thickness = 1.0f) {
    bevel_config = BevelBorder{light, dark, thickness, style};
    return *this;
  }
  // State edges. Hover follows the hover fill's highlighting rule (Split
  // only, because the ring is the only highlight in
  // FollowsMostRecentInput) but not with_skip_hover_override, which names
  // the fill: a toolbar button that raises an edge without changing colour
  // is exactly that combination. Pressed paints in either mode while the
  // widget is active and still hot, and it wins per edge over hover.
  // Clone-on-write for the state edges above.
  StateEdges &state_edges_for_write() {
    auto edges = std::make_shared<StateEdges>(
        state_edges ? *state_edges : StateEdges{});
    state_edges = edges;
    return *edges;
  }
  ComponentConfig &with_hover_border(const Border &border) {
    state_edges_for_write().hover_border = border;
    return *this;
  }
  ComponentConfig &with_hover_border(Color color, Size thickness,
                                     BorderStyle style = BorderStyle::Solid) {
    return with_hover_border(Border::all(color, thickness, style));
  }
  ComponentConfig &with_hover_border(Color color, float thickness = 1.0f,
                                     BorderStyle style = BorderStyle::Solid) {
    return with_hover_border(color, pixels(thickness), style);
  }
  ComponentConfig &with_pressed_border(const Border &border) {
    state_edges_for_write().pressed_border = border;
    return *this;
  }
  ComponentConfig &with_pressed_border(Color color, Size thickness,
                                       BorderStyle style = BorderStyle::Solid) {
    return with_pressed_border(Border::all(color, thickness, style));
  }
  ComponentConfig &with_pressed_border(Color color, float thickness = 1.0f,
                                       BorderStyle style = BorderStyle::Solid) {
    return with_pressed_border(color, pixels(thickness), style);
  }
  ComponentConfig &with_hover_bevel(const BevelBorder &bevel) {
    state_edges_for_write().hover_bevel = bevel;
    return *this;
  }
  ComponentConfig &with_hover_bevel(BevelStyle style,
                                    Color light = Color{255, 255, 255, 255},
                                    Color dark = Color{128, 128, 128, 255},
                                    float thickness = 1.0f) {
    return with_hover_bevel(BevelBorder{light, dark, thickness, style});
  }
  ComponentConfig &with_pressed_bevel(const BevelBorder &bevel) {
    state_edges_for_write().pressed_bevel = bevel;
    return *this;
  }
  ComponentConfig &with_pressed_bevel(BevelStyle style,
                                      Color light = Color{255, 255, 255, 255},
                                      Color dark = Color{128, 128, 128, 255},
                                      float thickness = 1.0f) {
    return with_pressed_bevel(BevelBorder{light, dark, thickness, style});
  }
  // Button variant APIs
  ComponentConfig &with_button_variant(ButtonVariant variant) {
    button_variant = variant;
    return *this;
  }

  // Icon for button, div, label, sprite and image. Center suits an
  // icon-only tab or stamp; with_icon_size overrides the 60%-of-height fit.
  ComponentConfig &with_icon(texture_manager::Texture texture,
                             texture_manager::Rectangle source_rect) {
    icon_texture = texture;
    icon_source_rect = source_rect;
    return *this;
  }
  /// Draw the icon instead of blitting one. The callback receives the
  /// icon's final rect, the resolved label colour and the control's state,
  /// and draws with the raw draw_* primitives. An icon-only button says
  /// nothing to a screen reader on its own, so name it here:
  /// `.with_icon_draw(draw_arrow_up, "Send")`.
  ComponentConfig &with_icon_draw(IconDrawFn fn,
                                  std::string_view accessible_name = "") {
    icon_draw = std::move(fn);
    if (!accessible_name.empty() && accessible.name.empty())
      accessible.name = std::string(accessible_name);
    return *this;
  }
  ComponentConfig &with_icon_position(IconPosition pos) {
    icon_position = pos;
    return *this;
  }
  ComponentConfig &with_icon_size(ComponentSize sz) {
    icon_size = sz;
    return *this;
  }

  // NEW: Explicit background color APIs
  ComponentConfig &with_background(Theme::Usage usage) {
    color_usage = usage;
    return *this;
  }
  ComponentConfig &with_custom_background(Color color) {
    color_usage = Theme::Usage::Custom;
    custom_color = color;
    return *this;
  }
  ComponentConfig &with_transparent_bg() {
    return with_custom_background(Color{0, 0, 0, 0});
  }
  ComponentConfig &with_custom_hover_bg(Color color) {
    hover_color = color;
    return *this;
  }
  // Painted while the widget is both active and hot, so sliding off a pressed
  // button clears it the way the click itself would not fire.
  ComponentConfig &with_custom_pressed_bg(Color color) {
    pressed_color = color;
    return *this;
  }
  // Scale while pressed, overriding Theme::press_scale. 1 opts this widget
  // out of a theme that turned it on. Needs ui_motion.h, which wires the
  // on_press rule.
  ComponentConfig &with_press_scale(float scale) {
    extensions.push_back(PressScale{scale});
    return *this;
  }
  // Crossfade the hover background instead of swapping it. Also ui_motion.
  ComponentConfig &with_hover_motion(float seconds = 0.15f) {
    extensions.push_back(HoverMotion{seconds});
    return *this;
  }
  ComponentConfig &with_skip_hover_override(bool skip = true) {
    skip_hover_override = skip;
    return *this;
  }
  // Insets the background fill alone, so a selected row can carry a
  // 27.7px chip inside a 32px pitch while its label, icon and badge stay
  // where layout put them. The four sides are independent because a real
  // row is not symmetric: its trailing edge usually keeps more room than
  // its leading one.
  //
  // percent() is a share of the widget's own box on that axis, unlike
  // layout padding, which reads the parent; pixels() zooms with an
  // Adaptive widget the way its padding and border do, and screen_pct()
  // reads the axis it insets. An unset side is zero. Opposing insets
  // wider than the box collapse the fill on that axis rather than
  // inverting it, and a negative inset still grows the fill past the box.
  //
  // Hover, a flat custom or selected fill and a gradient all paint this
  // one rect, and a pixel corner radius resolves against it, so the
  // radius describes the chip rather than the layout box. Border, shadow,
  // glow, content, custom draws and hit testing stay on the widget rect.
  ComponentConfig &with_background_inset(Padding inset) {
    bg_inset = inset;
    return *this;
  }
  // The symmetric spelling stays: h a side horizontally, v a side
  // vertically. Both are logical pixels now, so an Adaptive row zooms
  // its inset with its padding instead of holding device pixels.
  ComponentConfig &with_background_inset(float h, float v) {
    return with_background_inset(Padding{.top = pixels(v),
                                         .left = pixels(h),
                                         .bottom = pixels(v),
                                         .right = pixels(h)});
  }
  ComponentConfig &with_background_inset(float both) {
    return with_background_inset(both, both);
  }

  // Backwards-compatible aliases kept intentionally while call sites migrate.
  ComponentConfig &with_color_usage(Theme::Usage usage) {
    return with_background(usage);
  }
  ComponentConfig &with_custom_color(Color color) {
    return with_custom_background(color);
  }

  ComponentConfig &with_text_color(Theme::Usage usage) {
    text_color_usage = usage;
    return *this;
  }
  ComponentConfig &with_custom_text_color(Color color) {
    text_color_usage = Theme::Usage::Custom;
    custom_text_color = color;
    return *this;
  }

  // What disabled looks like, when the caller has tokens for it. Applied
  // exactly as stated -- no variant, no darkening on top -- while
  // with_disabled(true) keeps meaning no activation, no hover and the right
  // accessibility state. Unset keeps the theme's disabled look.
  ComponentConfig &with_disabled_background(Color color) {
    disabled_background = color;
    return *this;
  }
  ComponentConfig &with_disabled_text_color(Color color) {
    disabled_text_color = color;
    return *this;
  }

  ComponentConfig &with_auto_text_color(bool enabled = true) {
    auto_text_color = enabled;
    return *this;
  }
  // The original spelling, unchanged: with_mask_char('*').
  ComponentConfig &with_mask_char(char c) {
    return c == '\0' ? with_mask_char(std::string_view{})
                      : with_mask_char(std::string_view(&c, 1));
  }
  // A UTF-8 mask, so with_mask_char("\u2022") paints bullets. Only the
  // first grapheme cluster is kept -- the field repeats it once per
  // codepoint of the real text, and a two-character mask would make the
  // caret maths lie about where characters are. Empty clears the mask,
  // and invalid UTF-8 sanitizes the way pasted text does.
  ComponentConfig &with_mask_char(std::string_view mask) {
    const std::string clean = sanitize_utf8(mask);
    if (clean.empty())
      mask_char.reset();
    else
      mask_char = clean.substr(0, next_grapheme_end(clean, 0));
    return *this;
  }
  // Codepoints, not bytes: a 10-character name field holds ten Japanese
  // characters, where the old byte count stopped it at three and a bit.
  // Host text longer than the limit isn't truncated -- the field just
  // won't take more -- because silently eating a bound string is worse.
  ComponentConfig &with_max_length(size_t codepoints) {
    max_length = codepoints;
    return *this;
  }
  ComponentConfig &with_readonly(bool ro = true) {
    text_readonly = ro;
    return *this;
  }
  ComponentConfig &with_selectable_text(bool selectable = true) {
    text_selectable = selectable;
    return *this;
  }
  ComponentConfig &with_copy_disabled(bool disabled = true) {
    text_copy_disabled = disabled;
    return *this;
  }
  ComponentConfig &with_cut_disabled(bool disabled = true) {
    text_cut_disabled = disabled;
    return *this;
  }
  ComponentConfig &with_paste_disabled(bool disabled = true) {
    text_paste_disabled = disabled;
    return *this;
  }
  ComponentConfig &with_slider_style(const SliderStyle &style) {
    slider_style = style;
    return *this;
  }
  // Opt in to Shift+arrow (ten steps), Page Up/Down, Home and End.
  // The default flip is a separate decision, so a slider nobody asked
  // about keeps answering the arrows and nothing else.
  ComponentConfig &with_slider_keys(SliderKeys keys = SliderKeys{}) {
    slider_keys = keys;
    return *this;
  }

  ComponentConfig &with_segmented_style(const SegmentedStyle &style) {
    segmented_style = style;
    return *this;
  }
  ComponentConfig &with_radio_style(const RadioStyle &style) {
    radio_style = style;
    return *this;
  }
  ComponentConfig &with_toggle_style(const ToggleStyle &style) {
    toggle_style = style;
    return *this;
  }
  ComponentConfig &with_checkbox_mark_style(const CheckboxMarkStyle &style) {
    checkbox_mark_style = style;
    return *this;
  }
  // Draw the dropdown's indicator instead of appending " v" to its label.
  ComponentConfig &with_dropdown_chevron(const ChevronStyle &style = {}) {
    dropdown_chevron = style;
    return *this;
  }
  /// A thumb that stays this size on any track, instead of a quarter of
  /// whatever width it was given. The value maps over the track minus the
  /// thumb, and the row stands at least 44px tall so the drag has room.
  /// A screen-percent size is read against the screen height, or the thumb
  /// would be an ellipse: layout resolves x against the width.
  ComponentConfig &with_fixed_slider_thumb(Size thumb = h720(20.0f)) {
    if (thumb.dim == Dim::ScreenPercent)
      thumb.screen_reference = ScreenReference::Height;
    slider_fixed_thumb = thumb;
    return *this;
  }

  ComponentConfig &with_escape_blurs(bool blur = true) {
    text_escape_blurs = blur;
    return *this;
  }
  // CaretOnReplace::End for a field whose host rebinds whole drafts into it,
  // so the next keystroke continues the draft instead of going in front of
  // it. The default keeps the caret, which is what per-frame normalization
  // needs.
  ComponentConfig &with_caret_on_replace(CaretOnReplace placement) {
    text_caret_on_replace = placement;
    return *this;
  }
  ComponentConfig &with_toggle_indicators(const std::string &on,
                                          const std::string &off) {
    toggle_on_indicator = on;
    toggle_off_indicator = off;
    return *this;
  }

  ComponentConfig &
  with_checkbox_indicators(const std::string &checked,
                           const std::string &unchecked = " ") {
    checkbox_checked_indicator = checked;
    checkbox_unchecked_indicator = unchecked;
    return *this;
  }
  // Text indicators instead of the drawn triangle. The strings are
  // appended to the value, so include your own leading space.
  ComponentConfig &with_dropdown_indicators(const std::string &closed,
                                            const std::string &open) {
    dropdown_closed_indicator = closed;
    dropdown_open_indicator = open;
    return *this;
  }
  // A ceiling, not a floor: a small window still wins, and a cap above
  // the option count changes nothing. Every option stays reachable by
  // scroll and by keyboard, because the tray already scrolls.
  ComponentConfig &with_dropdown_max_visible_rows(size_t rows) {
    dropdown_max_visible_rows = rows;
    return *this;
  }
  ComponentConfig &with_dropdown_label_width(Size width) {
    dropdown_label_width = width;
    return *this;
  }
  /// Animate this widget's own state changes. Reduced motion still applies:
  /// transforms land and opacity or colour keeps a short fade.
  ComponentConfig &with_widget_motion(bool on = true) {
    widget_motion = on;
    return *this;
  }
  ComponentConfig &with_toggle_row_target(bool on = true) {
    toggle_row_target = on;
    return *this;
  }

  // Multiline configuration methods. The line height is shared: it is the
  // row height a text area's lines stack at and the row height a label's
  // wrapped or hard-broken lines stack at (HasLabel::line_height). Unset, a
  // label uses the face's measured line height.
  ComponentConfig &with_line_height(Size height) {
    text_area_line_height = height;
    return *this;
  }
  ComponentConfig &with_word_wrap(bool enabled) {
    text_area_word_wrap = enabled;
    // Labels read text_overflow, not text_area_word_wrap -- without this a
    // plain label silently stayed one line, so with_word_wrap only ever
    // wrapped a text_area.
    text_overflow = enabled ? TextOverflow::Wrap : TextOverflow::Clip;
    return *this;
  }
  ComponentConfig &with_max_lines(size_t max) {
    text_area_max_lines = max;
    return *this;
  }
  // Grow the field to fit its content instead of scrolling inside a fixed box.
  // with_max_lines caps the growth; past it the field scrolls as before.
  ComponentConfig &with_auto_grow(bool enabled = true) {
    text_area_auto_grow = enabled;
    return *this;
  }
  // Chat-composer Enter: submit on Enter, newline on Shift+Enter. Off by
  // default, so a text_area keeps Enter meaning newline.
  ComponentConfig &with_submit_on_enter(bool enabled = true) {
    text_area_submit_on_enter = enabled;
    return *this;
  }
  // One row: Enter submits, pasted breaks become spaces.
  // A composer's own caret and band, rather than the same blue in every
  // theme including the ones where it is not legible.
  ComponentConfig &with_caret(Color color, float width = 2.f) {
    text_caret_color = color;
    text_caret_width = width;
    return *this;
  }
  ComponentConfig &with_selection_color(Color color) {
    text_selection_color = color;
    return *this;
  }
  ComponentConfig &with_single_line(bool enabled = true) {
    text_area_single_line = enabled;
    return *this;
  }
  // Which shape text_field() draws. A composer that grows flips this on the
  // config it already has, at the call site it already has -- which matters
  // beyond tidiness, because an imm entity's identity is its call site, so
  // a branch between text_input() and text_area() is two fields however
  // unified the state is.
  ComponentConfig &with_multiline(bool enabled = true) {
    text_multiline = enabled;
    return *this;
  }
  ComponentConfig &with_virtual_list_overscan(size_t overscan) {
    virtual_list_overscan = overscan;
    return *this;
  }
  ComponentConfig &with_alignment(TextAlignment align) {
    label_alignment = align;
    return *this;
  }
  /// Hug the text, wrapping at max_w. Four settings that must agree: three of
  /// four caps the width and silently does not wrap. font_size is required
  /// because wrapping cannot measure without one.
  ComponentConfig &with_fit_content(Size max_w, Size font_size_) {
    size = ComponentSize{Size{Dim::Text}, Size{Dim::Text}};
    max_width = max_w;
    text_overflow = TextOverflow::Wrap;
    return with_font_size(font_size_);
  }

  /// TextOverflow::Wrap additionally needs with_font_size(): soft wrapping is
  /// only defined at a known size, and without one the text is auto-fit onto a
  /// single line instead. A hard '\n' breaks either way.
  ComponentConfig &with_text_overflow(TextOverflow overflow) {
    text_overflow = overflow;
    return *this;
  }
  ComponentConfig &with_letter_spacing(float spacing) {
    letter_spacing = spacing;
    letter_spacing_em.reset(); // last spelling wins, never both
    return *this;
  }
  // Tracking as a fraction of the font size: 0.05 is the same visual
  // tracking at every size, where a pixel amount is loose on small text
  // and invisible on display text. Opt-in, and it drops the historical
  // +1px constant for this label -- 0 means the face's own advances.
  ComponentConfig &with_letter_spacing_em(float em) {
    letter_spacing_em = em;
    letter_spacing.reset();
    return *this;
  }
  // Every ASCII digit takes the widest digit's advance, centred in it,
  // so columns of numbers line up and a changing value stops shifting
  // what follows it. Measurement and both renderers agree; the face
  // doesn't need tabular figures of its own.
  ComponentConfig &with_tabular_numbers(bool enabled = true) {
    tabular_numbers = enabled;
    return *this;
  }
  TextAdvance text_advance() const {
    return TextAdvance{letter_spacing_em, tabular_numbers.value_or(false)};
  }
  ComponentConfig &with_text_inset(float x, float y) {
    text_inset = Vector2Type{x, y};
    return *this;
  }
  ComponentConfig &with_text_inset(float both) {
    return with_text_inset(both, both);
  }
  ComponentConfig &with_text_offset(float x, float y = 0.f) {
    text_x_offset = x;
    text_y_offset = y;
    return *this;
  }
  ComponentConfig &with_cursor(CursorType cursor) {
    cursor_type = cursor;
    return *this;
  }
  ComponentConfig &with_rounded_corners(const std::bitset<4> &corners) {
    rounded_corners = corners;
    return *this;
  }
  ComponentConfig &with_rounded_corners(const RoundedCorners &corners) {
    rounded_corners = corners.get();
    return *this;
  }
  /// Corner rounding as a fraction of the widget's SHORT SIDE, 0..1, where
  /// 1 is a capsule and 0.5 is a corner a quarter of the short side -- not
  /// "half way to round", which is how the old spelling was read in every
  /// chip one consumer shipped. The same value is a few px on a row and a
  /// hundred on a panel; with_corner_radius is the fixed size and with_pill
  /// is the capsule, so reach for this only when scaling with the widget is
  /// the point.
  ComponentConfig &with_roundness_fraction(float r) {
    if (r > 1.f) {
      // Almost certainly pixels: both backends clamp the radius to half the
      // short side, so this silently draws a full pill rather than an r-px
      // corner. Warn once per value so immediate mode does not spam.
      warn_once(r,
                "with_roundness_fraction({}) is out of range: it is a 0..1 "
                "fraction of the short side and clamps to a full pill. Did "
                "you mean with_corner_radius({}) for {}px corners?",
                r, r, r);
    }
    roundness = r;
    corner_radius.reset();
    corner_radii.reset();
    return *this;
  }
  /// A capsule: corners at half the short side, whatever size the widget
  /// lands at. Spelled as a word because the number for it is 1, and 0.5 --
  /// the number people write believing it means stadium -- is half of that.
  ComponentConfig &with_pill() {
    if (!rounded_corners.has_value())
      rounded_corners = std::bitset<4>(0b1111);
    return with_roundness_fraction(1.f);
  }
  [[deprecated("0.5 is a quarter-round corner, not a pill: use "
               "with_pill(), with_corner_radius(px), or "
               "with_roundness_fraction(r) when scaling is the point")]]
  ComponentConfig &with_roundness(float r) {
    return with_roundness_fraction(r);
  }
  /// Corner rounding in pixels, the same on every widget it is applied to.
  ComponentConfig &with_corner_radius(float px) {
    corner_radius = px;
    roundness.reset();
    corner_radii.reset();
    return *this;
  }
  /// Four radii in pixels, for a corner that takes its card's radius on one
  /// side and its own on the other. The mask still gates.
  ComponentConfig &with_corner_radii(CornerRadii radii) {
    corner_radii = radii;
    roundness.reset();
    corner_radius.reset();
    return *this;
  }
  /// Which curve those radii are. Independent of how the radius was spelled,
  /// so a theme can make every corner continuous and a widget can opt out.
  ComponentConfig &with_corner_curve(CornerCurve curve) {
    corner_curve = curve;
    return *this;
  }
  ComponentConfig &with_segments(int s) {
    segments = s;
    return *this;
  }
  ComponentConfig &with_card(Size pad = pixels(12.f)) {
    return with_background(Theme::Usage::Surface)
        .with_rounded_corners(std::bitset<4>(0b1111))
        .with_padding(Padding::all(pad));
  }

  ComponentConfig &disable_rounded_corners() {
    rounded_corners = std::bitset<4>().reset();
    return *this;
  }
  ComponentConfig &with_debug_name(std::string_view name) {
    debug_name = name;
    return *this;
  }
  ComponentConfig &with_debug_name_prefix(std::string_view prefix) {
    debug_name_prefix = prefix;
    return *this;
  }
  std::string part_name(std::string_view part) const {
    return debug_part_name(debug_name_prefix, part);
  }
  ComponentConfig &with_accessible(AccessibleRole role,
                                   const std::string &name) {
    accessible.role = role;
    accessible.name = name;
    return *this;
  }
  ComponentConfig &with_accessible_name(const std::string &name) {
    accessible.name = name;
    return *this;
  }
  ComponentConfig &with_accessible_role(AccessibleRole role) {
    accessible.role = role;
    return *this;
  }
  ComponentConfig &with_accessible_value(const std::string &value) {
    accessible.value = value;
    return *this;
  }
  ComponentConfig &with_accessible_description(const std::string &desc) {
    accessible.description = desc;
    return *this;
  }
  bool has_accessible_override() const { return !accessible.empty(); }
  // Hover text. Placement flips at a screen edge the way a dropdown does.
  ComponentConfig &with_tooltip(const std::string &text, float delay = 0.5f) {
    tooltip_text = text;
    tooltip_delay = delay;
    return *this;
  }
  ComponentConfig &with_tooltip_placement(overlay::Placement placement) {
    tooltip_placement = placement;
    return *this;
  }
  ComponentConfig &with_tooltip_font_size(Size size) {
    tooltip_font_size = size;
    return *this;
  }
  ComponentConfig &with_tooltip_padding(float padding) {
    tooltip_padding = padding;
    return *this;
  }
  ComponentConfig &with_tooltip_gap(float gap) {
    tooltip_gap = gap;
    return *this;
  }
  // This widget's tooltip paint. Each field stands alone: one you don't
  // set still comes from the theme.
  ComponentConfig &with_tooltip_style(TooltipStyle style) {
    tooltip_style = style;
    return *this;
  }
  ComponentConfig &with_tooltip_corner_radius(float radius) {
    if (!tooltip_style)
      tooltip_style = TooltipStyle{};
    tooltip_style->corner_radius = radius;
    return *this;
  }
  // Hit rule for overlaps: highest layer wins; on a tie the element later
  // in tree (paint) order wins -- so a close-x button drawn after its tab,
  // or nested inside it, takes the click.
  ComponentConfig &with_render_layer(int layer) {
    render_layer = layer;
    return *this;
  }
  /// Where this element sits among its siblings, whatever order the code
  /// built them in. Lower first, negatives allowed, and siblings that tie
  /// keep build order, so the default 0 everywhere changes nothing.
  ///
  /// This is the property `mk(parent, index)` looks like and isn't: that
  /// index only feeds an identity hash, so moving a row above an input used
  /// to mean moving its source past everything it was written after, hoisted
  /// variables and all. Now the row says `with_order(-1)` and stays put in
  /// the function.
  ///
  /// Autolayout sorts the child list itself, once, before measuring. That
  /// choice is the whole design: layout, paint, hit-testing, the inspector
  /// and tab order all walk that list, so they cannot come to different
  /// conclusions about where an element is. Tab order following what's on
  /// screen is a deliberate break from CSS, where `order` leaves navigation
  /// in document order and focus jumps backwards across the screen; there's
  /// no document here to stay faithful to, only a source file. An absolute
  /// child keeps its position and only changes who paints and hits on top
  /// when siblings overlap. Order is per parent, never inherited, and it
  /// doesn't belong inside a drag-reorder group, where the drag owns order.
  ComponentConfig &with_order(int sibling_order) {
    order = sibling_order;
    return *this;
  }
  // Put this panel in the world pass at `z`, through `camera`, instead of
  // in the screen pass that runs after the whole world. Position and size
  // become world units, so an absolute position is where the panel sits on
  // the canvas. The screen renderers skip the subtree; a WorldQueue draws
  // it beside the game's own world draws, which is what lets a node in
  // front tuck it underneath. Hit testing uses the same camera.
  ComponentConfig &with_world_anchor(WorldCamera camera, float z = 0.f) {
    world_anchor = WorldAnchor{camera, z};
    skip_grid_snap = true;
    return *this;
  }
  // bg: behind fill; fg: over own primitives; over: over whole subtree.
  ComponentConfig &with_on_draw_bg(RenderPrimitive::DrawCallback fn) {
    on_draw_bg = std::move(fn);
    return *this;
  }
  ComponentConfig &with_on_draw_fg(RenderPrimitive::DrawCallback fn) {
    on_draw_fg = std::move(fn);
    return *this;
  }
  ComponentConfig &with_on_draw_over(RenderPrimitive::CustomDrawFn fn) {
    on_draw_over = std::move(fn);
    return *this;
  }

  ComponentConfig &with_on_submit(OnSubmitFn fn) {
    on_submit = std::move(fn);
    return *this;
  }
  // Linear gradient fill, shaped by the widget's rounded corners and
  // background inset exactly as a flat fill is, and hovered the same way:
  // each stop takes the flat fill's automatic tint, while an explicit
  // with_custom_hover_bg() or with_skip_hover_override() still wins.
  // Precedence: a set gradient replaces the flat fill from
  // with_custom_background()/with_background() in both renderers, whichever
  // order the calls come in — the flat colour still seeds HasColor
  // (hover/border inputs) but is not painted while a gradient is set, and
  // auto-contrast text seeds from the gradient stops
  // (gradient_background_hint), not the flat colour. Transparent stops
  // still replace the fill; drop the gradient to get the flat fill back.
  ComponentConfig &with_gradient(Color from, Color to, bool horizontal = true) {
    gradient = GradientFill{from, to, horizontal};
    return *this;
  }
  // The same fill from named stops: {{0.f, red}, {0.5f, green}, {1.f, blue}}.
  // Positions clamp and the end colours extend to the edges, two stops at
  // one position paint a hard edge, and one stop is flat. No stops at all
  // clears the gradient, because the latest call is the one that meant it.
  ComponentConfig &with_gradient_stops(std::span<const GradientStop> stops,
                                       bool horizontal = true) {
    const std::vector<GradientStop> normalized =
        normalized_gradient_stops(stops);
    if (normalized.size() < 2) {
      gradient.reset();
      return *this;
    }
    gradient = GradientFill{normalized.front().color, normalized.back().color,
                            horizontal};
    gradient->inner_stops.assign(normalized.begin() + 1, normalized.end() - 1);
    return *this;
  }
  ComponentConfig &
  with_gradient_stops(std::initializer_list<GradientStop> stops,
                      bool horizontal = true) {
    return with_gradient_stops(
        std::span<const GradientStop>(stops.begin(), stops.size()), horizontal);
  }
  // A line drawn over the fill, endpoints normalized 0..1 in rect space.
  // Each call adds one, in order, so a cross is two with_line calls on one
  // widget rather than two widgets that have to agree on a rect.
  ComponentConfig &with_line(Vector2Type from, Vector2Type to, Color color,
                             float thickness = 1.f) {
    lines.push_back(LineStroke{from, to, color, thickness});
    return *this;
  }
  // The same, for a list the caller already has. Appends, like with_line.
  ComponentConfig &with_lines(std::span<const LineStroke> strokes) {
    lines.insert(lines.end(), strokes.begin(), strokes.end());
    return *this;
  }
  ComponentConfig &with_lines(std::initializer_list<LineStroke> strokes) {
    return with_lines(
        std::span<const LineStroke>(strokes.begin(), strokes.size()));
  }
  // A filled or stroked path over the fill, in pixels from the widget's
  // top-left, painted by the renderer rather than a draw callback so it
  // keeps the widget's clip, opacity, rotation and place in the order.
  // Each call adds one, in order.
  ComponentConfig &with_path_filled(Path path, Color color,
                                    float tolerance = 0.25f) {
    paths.push_back(
        PathPaint{std::move(path), color, true, 1.f, {}, tolerance});
    return *this;
  }
  ComponentConfig &with_path_stroked(Path path, float width, Color color,
                                     DashPattern dash = {},
                                     float tolerance = 0.25f) {
    paths.push_back(PathPaint{std::move(path), color, false, width,
                              std::move(dash), tolerance});
    return *this;
  }
  ComponentConfig &with_disabled(bool dis) {
    disabled = dis;
    return *this;
  }
  ComponentConfig &with_hidden(bool hide) {
    hidden = hide;
    return *this;
  }
  ComponentConfig &with_skip_tabbing(bool skip) {
    skip_when_tabbing = skip;
    return *this;
  }
  /// Tab stays in this subtree, and UIContext remembers which widget in it
  /// had focus: ctx.set_active_focus_scope(pane.id()) gives a split view
  /// each pane's caret back on a switch (hanabi #335).
  ComponentConfig &with_focus_scope(bool scope = true) {
    focus_scope = scope;
    return *this;
  }
  /// One Tab stop for the focusable descendants: arrows along this
  /// container's flex direction move real focus between them, Tab moves
  /// between groups and ordinary controls, and clicking a member still
  /// focuses that member. The group root itself is not a stop, in the same
  /// way a toolbar is not a button. Unlike a tray, no child is stamped
  /// SkipWhenTabbing; membership is worked out from the tree each frame.
  ComponentConfig &with_focus_group(bool group = true) {
    focus_group = group;
    return *this;
  }
  ComponentConfig &with_focus_ring_offset(float offset) {
    focus_ring_offset = offset;
    return *this;
  }
  ComponentConfig &with_focus_ring_thickness(float thickness) {
    focus_ring_thickness = thickness;
    return *this;
  }
  ComponentConfig &with_focus_ring_dotted(bool dotted = true) {
    focus_ring_dotted = dotted;
    return *this;
  }
  /// Pad the hit box by this much on each side without drawing any bigger,
  /// so a preset can give a 20pt button a 24pt target instead of leaving
  /// every caller to add HasHitExpand by hand and remember to do it again at
  /// the next call site. A later call replaces it, zero included.
  ComponentConfig &with_hit_expand(float pad_x, float pad_y) {
    hit_expand = Vector2Type{pad_x, pad_y};
    return *this;
  }
  ComponentConfig &with_focus_ring_style(FocusRingStyle style) {
    focus_ring_style = style;
    return *this;
  }
  /// While focused, WidgetUp/WidgetDown belong to this widget (a value to
  /// adjust, a list to step) rather than moving focus off it.
  ComponentConfig &with_consumes_directional_input(bool consumes = true) {
    consumes_directional_input = consumes;
    return *this;
  }
  /// Invisible to the mouse: whatever is behind it is hit instead. Distinct
  /// from with_skip_tabbing, which is keyboard focus order only.
  ComponentConfig &with_ignore_pointer_events(bool ignore = true) {
    ignore_pointer_events = ignore;
    return *this;
  }
  ComponentConfig &with_inert(bool on = true) {
    inert = on;
    return *this;
  }
  ComponentConfig &with_draw_only(bool on = true) {
    draw_only = on;
    return *this;
  }
  ComponentConfig &with_takes_focus(bool takes = true) {
    takes_focus = takes;
    return *this;
  }
  ComponentConfig &with_hoverable(bool on = true) {
    hoverable = on;
    return *this;
  }

  ComponentConfig &with_shortcut(int action,
                                 std::function<bool(Entity &)> handler) {
    shortcuts.push_back(ShortcutBinding{action, std::move(handler)});
    return *this;
  }
  template <typename Action>
    requires std::is_enum_v<Action>
  ComponentConfig &with_shortcut(Action action,
                                 std::function<bool(Entity &)> handler) {
    return with_shortcut(static_cast<int>(action), std::move(handler));
  }
  ComponentConfig &with_pseudo_locale_exempt(bool exempt = true) {
    pseudo_locale_exempt = exempt;
    return *this;
  }
  ComponentConfig &with_skip_grid_snap(bool skip = true) {
    skip_grid_snap = skip;
    return *this;
  }
  ComponentConfig &with_select_on_focus(bool select) {
    select_on_focus = select;
    return *this;
  }
  ComponentConfig &with_click_activation(ClickActivationMode mode) {
    click_activation = mode;
    return *this;
  }
  // Float overload for backwards compatibility
  ComponentConfig &with_translate(float x, float y) {
    translate_x = pixels(x);
    translate_y = pixels(y);
    return *this;
  }
  // Size overload for resolution-scaled translation
  ComponentConfig &with_translate(Size x, Size y) {
    translate_x = x;
    translate_y = y;
    return *this;
  }
  ComponentConfig &with_opacity(float v) {
    opacity = v;
    return *this;
  }
  /// Apply visual scale after layout (bypasses layout recalculation).
  /// Use this for smooth scale animations instead of changing size.
  ComponentConfig &with_scale(float s) {
    scale = s;
    return *this;
  }
  /// Scale the axes apart: a squash, or a panel that grows one way.
  /// The whole subtree follows, glyphs and custom draws included.
  ComponentConfig &with_scale_xy(float x, float y) {
    scale_x = x;
    scale_y = y;
    return *this;
  }
  ComponentConfig &with_scale_x(float x) {
    scale_x = x;
    return *this;
  }
  ComponentConfig &with_scale_y(float y) {
    scale_y = y;
    return *this;
  }
  /// Lean the whole subtree, in degrees. A speed-lines panel, a tab that
  /// isn't a rectangle, an italic that includes the box.
  ComponentConfig &with_skew(float x, float y) {
    skew_x = x;
    skew_y = y;
    return *this;
  }
  ComponentConfig &with_skew_x(float deg) {
    skew_x = deg;
    return *this;
  }
  ComponentConfig &with_skew_y(float deg) {
    skew_y = deg;
    return *this;
  }
  /// Turn the plane the subtree is painted on. Pair it with
  /// with_perspective for real convergence; without one it's the
  /// orthographic tilt, which foreshortens and doesn't converge.
  ComponentConfig &with_rotate_x(float deg) {
    rotate_x = deg;
    if (perspective_record) perspective_record->rotate_x_deg = deg;
    return *this;
  }
  ComponentConfig &with_rotate_y(float deg) {
    rotate_y = deg;
    if (perspective_record) perspective_record->rotate_y_deg = deg;
    return *this;
  }
  ComponentConfig &with_perspective(float distance) {
    perspective = distance;
    if (perspective_record) perspective_record->distance = distance;
    return *this;
  }
  /// Mask this element and its children to its own box, inset per side,
  /// with an optional feather measured inward. The reveal a scissor
  /// can't soften, and it follows the panel through a flip.
  ComponentConfig &with_clip_inset(ClipInset inset) {
    clip_inset = inset;
    return *this;
  }
  ComponentConfig &with_clip_inset(float top, float right, float bottom,
                                   float left, float feather = 0.f) {
    clip_inset = ClipInset{top, right, bottom, left, feather};
    return *this;
  }
  ComponentConfig &with_rotation(float deg) {
    rotation = deg;
    return *this;
  }
  /// Tilt this whole subtree in 3D, as one call. This is the same
  /// Transform2D with_rotate_x/y and with_perspective(distance) build,
  /// not an offscreen system beside it.
  ComponentConfig &with_perspective(float rotate_x_deg, float rotate_y_deg,
                                    float distance = 900.f) {
    rotate_x = rotate_x_deg;
    rotate_y = rotate_y_deg;
    perspective = distance;
    perspective_record = PerspectiveTransform{
        rotate_x_deg, rotate_y_deg, distance, origin_x, origin_y};
    return *this;
  }
  ComponentConfig &with_shader(graphics::ShaderType &s) {
    shader = &s;
    element_shader.reset(); // a plain program carries no element's values
    return *this;
  }
  // The same scope, with this element's uniform block, progress and clip
  // mask uploaded just before it draws (ElementShader in components.h).
  ComponentConfig &with_element_shader(ElementShader effect) {
    shader = effect.shader;
    element_shader =
        std::make_shared<const ElementShader>(std::move(effect));
    return *this;
  }
  ComponentConfig &with_blend_mode(blend::Mode m) {
    blend_mode = m;
    return *this;
  }
  ComponentConfig &with_blur(float radius) {
    blur = radius;
    return *this;
  }
  // Glass. The renderer resolves everything already painted under this
  // widget's rounded rect, blurs it and lays the tint over it, before the
  // widget's own fill -- so a translucent background works as the tint
  // too, and the tint here can stay transparent. Radius is logical
  // pixels. On sokol this asks for the readable window frame; setting
  // Config::readable_frame avoids spending the first frame sharp.
  ComponentConfig &with_backdrop_blur(BackdropBlur material) {
    backdrop_blur = material;
    return *this;
  }
  ComponentConfig &with_backdrop_blur(float radius,
                                      Color tint = Color{255, 255, 255, 0},
                                      float saturation = 1.f) {
    backdrop_blur = BackdropBlur{radius, tint, saturation};
    return *this;
  }
  ComponentConfig &with_unit_motion(TextUnitMotion m) {
    unit_motion = m;
    return *this;
  }
  // progress_bar / circular_progress tween to a changed value instead of
  // jumping, and sweep when the caller does not know one yet. Off unless
  // asked: existing callers keep the value they wrote, exactly. Both calls
  // edit the one extension, in whichever order they come.
  ComponentConfig &with_value_motion(float seconds = 0.3f) {
    value_motion().seconds = seconds;
    return *this;
  }
  ComponentConfig &with_indeterminate(float period = 1.0f, bool on = true) {
    ValueMotion &m = value_motion();
    m.indeterminate = on;
    m.period = period;
    return *this;
  }
  ComponentConfig &with_empty_state(std::function<void(Entity &)> build) {
    extensions.push_back(EmptyState{std::move(build)});
    return *this;
  }
  // hsplit_pane / vsplit_pane glide when the code sets a new ratio (a
  // collapse button, a restored layout). Dragging stays 1:1 either way.
  ComponentConfig &with_ratio_motion(float seconds = 0.3f) {
    extensions.push_back(RatioMotion{seconds});
    return *this;
  }
  ComponentConfig &with_origin(float x, float y) {
    origin_x = x;
    origin_y = y;
    if (perspective_record) {
      perspective_record->origin_x = x;
      perspective_record->origin_y = y;
    }
    return *this;
  }
  ValueMotion &value_motion() {
    for (std::any &ext : extensions)
      if (ValueMotion *m = std::any_cast<ValueMotion>(&ext))
        return *m;
    extensions.push_back(ValueMotion{});
    return *std::any_cast<ValueMotion>(&extensions.back());
  }
  template <typename T> ComponentConfig &with(T ext) {
    extensions.push_back(std::move(ext));
    return *this;
  }
  ComponentConfig &with_flex_direction(FlexDirection dir) {
    flex_direction = dir;
    flex_direction_is_explicit = true;
    return *this;
  }
  ComponentConfig &with_justify_content(JustifyContent jc) {
    justify_content = jc;
    return *this;
  }
  ComponentConfig &with_align_items(AlignItems ai) {
    align_items = ai;
    return *this;
  }
  ComponentConfig &with_self_align(SelfAlign sa) {
    self_align = sa;
    return *this;
  }
  /// Flex wrap: whether CHILDREN flow onto a new row/column. NOT text
  /// wrapping -- for that use with_text_overflow(TextOverflow::Wrap).
  ComponentConfig &with_no_wrap() {
    flex_wrap = FlexWrap::NoWrap;
    return *this;
  }
  ComponentConfig &with_placeholder(std::string hint) {
    placeholder = std::move(hint);
    return *this;
  }
  ComponentConfig &with_placeholder_color(Color color) {
    placeholder_color = color;
    return *this;
  }
  ComponentConfig &with_text_focus_border(
      Color color, Size thickness,
      BorderStyle style = BorderStyle::Solid) {
    text_focus_border = TextFocusBorder{color, thickness, style};
    return *this;
  }
  ComponentConfig &with_text_focus_border(
      Color color, float thickness = 2.0f,
      BorderStyle style = BorderStyle::Solid) {
    return with_text_focus_border(color, pixels(thickness), style);
  }
  // Focus doesn't touch the edge. A sunken field stays sunken and the caret
  // carries the state, which is how the chrome this exists for behaves.
  ComponentConfig &without_text_focus_border() {
    text_focus_border = TextFocusBorder{Color{}, pixels(0.f)};
    return *this;
  }
  // The border to paint over a focused field, or nothing when focus leaves
  // the resting edge alone. One answer for text_input and text_area, which
  // each hard-coded their own copy of it.
  std::optional<Border> resolved_text_focus_border(const Theme &theme) const {
    if (text_focus_border) {
      if (!text_focus_border->enabled())
        return {};
      return Border::all(text_focus_border->color,
                         text_focus_border->thickness, text_focus_border->style);
    }
    if (theme.text_focus_border_thickness <= 0.f)
      return {};
    return Border::all(theme.text_focus_border_color.value_or(theme.accent),
                       pixels(theme.text_focus_border_thickness),
                       theme.text_focus_border_dotted ? BorderStyle::Dotted
                                                      : BorderStyle::Solid);
  }
  /// Flex wrap: lets CHILDREN flow onto a new row/column. NOT text wrapping --
  /// adding this to a label that overflows does nothing. Use
  /// with_text_overflow(TextOverflow::Wrap) for text.
  ComponentConfig &with_wrap() {
    flex_wrap = FlexWrap::Wrap;
    return *this;
  }
  /// See with_wrap: this is child layout, not text.
  ComponentConfig &with_flex_wrap(FlexWrap fw) {
    flex_wrap = fw;
    return *this;
  }
  ComponentConfig &with_debug_wrap(bool enabled = true) {
    debug_wrap = enabled;
    return *this;
  }
  ComponentConfig &with_gap(Size gap_size) {
    flex_gap = gap_size;
    return *this;
  }

  [[deprecated("Use with_overflow(Overflow::Hidden) instead")]]
  ComponentConfig &with_clip_children(bool enabled = true) {
    clip_children = enabled;
    return *this;
  }

  /// Clip this subtree to a polygon, points normalized to the box, so
  /// {0,0},{0.7,0},{0.4,1},{0,1} is a diagonal sweep front. Concave is
  /// fine; ancestor scissors still apply inside the capture, and
  /// clipped-away corners don't take clicks. Raylib paints it, other
  /// backends log @notimplemented once and draw the subtree unclipped.
  ComponentConfig &with_clip_path(std::span<const Vector2Type> points) {
    clip_path = ClipPath{{points.begin(), points.end()}};
    return *this;
  }
  ComponentConfig &with_clip_path(std::initializer_list<Vector2Type> points) {
    return with_clip_path(
        std::span<const Vector2Type>{points.begin(), points.size()});
  }

  /// Set overflow behavior on a single axis (Axis::X or Axis::Y).
  ComponentConfig &with_overflow(Overflow overflow, Axis axis) {
    if (axis == Axis::X)
      overflow_x = overflow;
    else if (axis == Axis::Y)
      overflow_y = overflow;
    return *this;
  }

  /// Set overflow behavior on both axes at once.
  ComponentConfig &with_overflow(Overflow overflow) {
    overflow_x = overflow;
    overflow_y = overflow;
    return *this;
  }

  // Clip this container to the rectangle it actually paints once it is
  // turned, corners included, instead of to an axis-aligned scissor. Opt-in
  // because a scissor is free and this is not: each run of clipped content
  // costs an offscreen pass over the container's bounds, pooled by size.
  // Unturned, this changes nothing.
  ComponentConfig &with_rotated_clip(bool enabled = true) {
    rotated_clip = enabled;
    return *this;
  }

  ComponentConfig &with_scrollbar_gutter(bool enabled = true) {
    scrollbar_gutter = enabled;
    return *this;
  }

  // The bar this view draws: thickness, minimum thumb, both colours, where
  // the track sits and how far the thumb stands inside it. Unset leaves the
  // component alone, so a rebuild with no opinion does not reset a bar the
  // app set on the entity itself.
  ComponentConfig &with_scrollbar(const ScrollbarStyle &style) {
    scrollbar_style = style;
    return *this;
  }

  // Search hits, errors and bookmarks in the track, in content pixels.
  // Stating marks replaces them, an empty vector clears them, and not
  // stating them leaves whatever the app set on HasScrollView.
  ComponentConfig &with_scroll_marks(std::vector<ScrollMark> marks) {
    scroll_marks = std::move(marks);
    return *this;
  }

  /// When this view's scrollbar shows. WhileActive is macOS overlay
  /// scrollers: nothing at rest, a bar while the view is being scrolled or
  /// pointed at, then gone again. Pair it with with_scrollbar_gutter() when
  /// the bar shouldn't paint over chrome at the trailing edge; the gutter is
  /// reserved either way, so the content doesn't move as the bar comes and
  /// goes.
  ComponentConfig &with_scrollbar_visibility(ScrollbarVisibility v) {
    scrollbar_visibility = v;
    return *this;
  }

  /// Scroll physics, all opt-in and all off by default. Smoothing takes a
  /// per-60fps-frame fraction (~0.25 glides); the time constant states the
  /// same glide in seconds and wins when both are set.
  ComponentConfig &with_scroll_smoothing(float fraction) {
    scroll_options.smoothing = fraction;
    return *this;
  }
  ComponentConfig &with_scroll_time_constant(float seconds) {
    scroll_options.time_constant_s = seconds;
    return *this;
  }
  /// A notch gives the view a velocity that carries and decays, instead of
  /// a target the offset merely lerps after.
  ComponentConfig &with_scroll_momentum(bool enabled = true) {
    scroll_options.momentum = enabled;
    return *this;
  }
  /// A wheel at an end stretches past it with resistance and springs back.
  /// The view absorbs that delta, so it no longer chains to its parent.
  ComponentConfig &with_rubber_band(bool enabled = true) {
    scroll_options.rubber_band = enabled;
    return *this;
  }
  /// Precise trackpad deltas already arrive smoothed by the OS; land them
  /// directly rather than easing them a second time.
  ComponentConfig &with_trackpad_bypassing_smoothing(bool enabled = true) {
    scroll_options.trackpad_bypasses_smoothing = enabled;
    return *this;
  }

  /// PageUp/PageDown/Home/End scroll this view while focus is in it, or
  /// while the pointer is over it. A focused field keeps its own keys.
  ComponentConfig &with_keyboard_scroll(bool enabled = true) {
    scroll_options.keyboard_scroll = enabled;
    return *this;
  }
  /// Invert the wheel for this view. The field has existed for a while;
  /// this is the config door it never got.
  ComponentConfig &with_invert_scroll(bool enabled = true) {
    scroll_options.invert_scroll = enabled;
    return *this;
  }
  /// Views sharing a non-zero id scroll together, each still clamped to its
  /// own content and written only on its enabled axes.
  ComponentConfig &with_scroll_sync_group(size_t group) {
    scroll_options.sync_group = group;
    return *this;
  }
  /// Wheel speed as a Size, so h720(20) is the same notch on any window.
  ComponentConfig &with_scroll_speed(Size speed) {
    scroll_options.speed = speed;
    return *this;
  }
  ComponentConfig &with_scroll_speed_precise(Size speed) {
    scroll_options.speed_precise = speed;
    return *this;
  }
  /// Fade into `color` (the theme background by default) at each edge that
  /// still hides content. An edge you have reached does not fade.
  ComponentConfig &with_scroll_edge_fade(Size extent) {
    scroll_options.edge_fade = extent;
    return *this;
  }
  ComponentConfig &with_scroll_edge_fade(Size extent, Color color) {
    scroll_options.edge_fade = extent;
    scroll_options.edge_fade_color = color;
    return *this;
  }
  /// Grab more than you see: a hit thickness growing inward from the edge.
  ComponentConfig &with_scrollbar_hit_thickness(Size thickness) {
    scroll_options.scrollbar_hit_thickness = thickness;
    return *this;
  }
  /// Draw the bar this thick while the pointer is on it or dragging it.
  ComponentConfig &with_scrollbar_hover_thickness(Size thickness) {
    scroll_options.scrollbar_hover_thickness = thickness;
    return *this;
  }
  /// A direct child just became visible in the viewport.
  ComponentConfig &with_on_enter_viewport(std::function<void(EntityID)> fn) {
    scroll_options.on_enter_viewport = std::move(fn);
    return *this;
  }
  /// scroll_progress() changed; {0,0} at the start, {1,1} at the end.
  ComponentConfig &with_on_scroll_progress(
      std::function<void(Vector2Type)> fn) {
    scroll_options.on_scroll_progress = std::move(fn);
    return *this;
  }

  /// Enable drag-and-drop reordering of this container's children.
  /// Equivalent to what drag_group() used to do.
  ComponentConfig &with_draggable_children(bool enabled = true) {
    draggable_children = enabled;
    return *this;
  }

  /// A press-drag-release on this element: the HasDragListener divider and
  /// slider already used, reachable from a config at last (hanabi #287).
  ///
  /// The element becomes hit-testable, the press keeps belonging to it
  /// once the cursor leaves, hot stays locked to it so with_cursor() holds
  /// for the whole sweep, and ElementResult::drag_down() answers on the
  /// next build pass -- immediately, with no dead zone, so a scrubber can
  /// anchor on ctx.mouse.press_pos and read ctx.mouse.pos rather than
  /// accumulating deltas that detach at a clamp. dragging() is the same
  /// press past with_drag_threshold().
  ///
  /// A press that starts on a child belongs to the child until it crosses
  /// this element's threshold, then this element claims it and the child
  /// never clicks; released before that, it was a tap on the child. A drag
  /// listener that can claim a press wins over with_draggable_children for
  /// that press: one press gets one drag, so do not wrap a reorder group
  /// in one and expect both.
  ///
  /// Like a divider this is a focus and Tab stop; with_takes_focus(false)
  /// and with_skip_tabbing(true) are the opt-outs for a purely pointer
  /// rail. On a button the click still activates as the theme says (press,
  /// by default) -- a scrubber that must not click is a div. A widget that
  /// owns its own drag (slider track, text area, colour editor) keeps its
  /// callback; the threshold still applies to it.
  ComponentConfig &with_draggable(bool enabled = true) {
    drag_listener = enabled;
    return *this;
  }

  /// with_draggable(), plus a callback for every frame the press is this
  /// element's, the release frame included so the final position lands.
  /// Most callers want the polled drag_down() instead, in normal control
  /// flow on the next build.
  ComponentConfig &
  with_drag_listener(std::function<void(Entity &)> callback) {
    drag_listener = true;
    on_drag = std::move(callback);
    return *this;
  }

  /// How far a press travels before it is a drag, in rect() pixels,
  /// instead of the library-wide 6. Implies with_draggable(). 0 means any
  /// movement at all.
  ComponentConfig &with_drag_threshold(float px) {
    drag_listener = true;
    drag_threshold_px = std::isfinite(px) ? std::max(0.f, px) : 0.f;
    return *this;
  }
  /// Name this drag group. Drops carry the name, and accept lists match on
  /// it. Naming a group makes it one, so this also enables draggable
  /// children.
  ComponentConfig &with_drag_group_id(std::string id) {
    drag_group_id = std::move(id);
    draggable_children = true;
    return *this;
  }

  /// Only take drops from these named groups. The list is exact: include
  /// this group's own name if it should still reorder its own children, and
  /// pass an empty list to take nothing. A group that will not take the item
  /// shows no spacer and the drop cancels, instead of the screen having to
  /// undo a drop it never wanted.
  ComponentConfig &
  with_drag_accept_from(std::initializer_list<std::string_view> names) {
    drag_accept_from = std::vector<std::string>(names.begin(), names.end());
    draggable_children = true;
    return *this;
  }
  ComponentConfig &with_drag_accept_from(std::vector<std::string> names) {
    drag_accept_from = std::move(names);
    draggable_children = true;
    return *this;
  }

  /// Animate drags that start in this group: the preview lifts and leans,
  /// siblings glide, and the drop flies into place with the throw in it.
  /// Off unless asked, and skipped whole under reduced or instant motion,
  /// so no existing caller moves a pixel. Give each draggable child a
  /// mk_item(parent, item_key) rather than its index, or the flying preview
  /// will be whatever the reorder moved into that index, and a card dropped
  /// in another group will not even be the same entity.
  ComponentConfig &with_drag_motion(DragMotion motion = {}) {
    drag_motion = motion;
    draggable_children = true;
    return *this;
  }

  /// tab_container: tabs drag to reorder, and out of the strip. Reorders
  /// arrive in DragGroupState::events and a release outside the strip in
  /// drag_outs, which is where a workspace floats the panel. A strip takes
  /// only its own tabs unless with_drag_accept_from says otherwise.
  ComponentConfig &with_draggable_tabs(bool enabled = true) {
    draggable_tabs = enabled;
    return *this;
  }

  /// Override the scaling mode for this specific component.
  /// Proportional: pixels() = fixed hardware pixels (ignores ui_scale).
  /// Adaptive: pixels() = logical pixels * ui_scale (web-like zoom).
  ComponentConfig &with_scaling_mode(ScalingMode mode) {
    scaling_mode = mode;
    return *this;
  }
  ComponentConfig &with_font(const std::string &font_name_, Size font_size_) {
    font_name = font_name_;
    font_size = font_size_;
    font_size_explicitly_set = true;
    font_size_is_default = false;
    return *this;
  }

  ComponentConfig &with_font(const std::string &font_name_, FontSize tier) {
    font_name = font_name_;
    return with_font_size(tier);
  }

  // Float overload for backwards compatibility - converts to pixels
  ComponentConfig &with_font(const std::string &font_name_,
                             float font_size_px) {
    return with_font(font_name_, pixels(font_size_px));
  }

  // Select a weight variant of the current font (resolved to a registered
  // "<font>@<weight>" font at render, falling back to the base font).
  ComponentConfig &with_font_weight(colors::FontWeight weight) {
    font_weight = weight;
    return *this;
  }

  // Render the label as a sequence of colored runs on one line (e.g. a green
  // "+4" then a red "-2"). Sets `label` to the concatenated text so layout,
  // measurement, and overflow behave exactly like a normal label.
  ComponentConfig &with_styled_label(std::vector<TextSpan> spans) {
    styled_label = std::move(spans);
    label.clear();
    for (const auto &s : styled_label)
      label += s.text;
    return *this;
  }

  // A sentence with things in it: "Click the [model:watermelon] to go home".
  // Parse after translation and formatting, never before, so a locale can
  // put the watermelon wherever its grammar wants. Explicit rather than
  // with_label guessing, because plenty of real copy has brackets in it.
  ComponentConfig &with_rich_label(const std::string &text) {
    label = text;
    rich_label = true;
    styled_label.clear();
    return *this;
  }

  /// Put trailing meta on the far edge of a labelled widget:
  /// `Save game .......... Ctrl+S`. The label expands into what the meta
  /// leaves and truncates there (ask for TextOverflow::Ellipsis to see the
  /// dots; Wrap becomes Ellipsis, since a slot is one line), while the meta
  /// is sized to its text and never crushed. RTL mirroring flips the pair
  /// with the rest of the row. A widget with no label ignores it, as does anything that is not a div or a button.
  ComponentConfig &with_meta(LabelMeta meta) {
    label_meta = std::move(meta);
    return *this;
  }
  ComponentConfig &with_meta(std::string_view text, float gap = 16.f) {
    return with_meta(LabelMeta{std::string(text), gap, std::nullopt});
  }
  ComponentConfig &with_meta(std::string_view text, Color color,
                             float gap = 16.f) {
    return with_meta(LabelMeta{std::string(text), gap, color});
  }

  /// Set only the font size, leaving the font name to be resolved from
  /// the default font. Use this when you want a custom size but the
  /// theme/default font name.
  ComponentConfig &with_font_size(Size font_size_) {
    font_size = font_size_;
    font_size_explicitly_set = true;
    font_size_is_default = false;
    warn_if_off_the_type_scale(font_size_);
    return *this;
  }

  /// Float overload for backwards compatibility - converts to pixels
  ComponentConfig &with_font_size(float font_size_px) {
    return with_font_size(pixels(font_size_px));
  }

  /// Size the text to its box instead of the type scale. For genuinely
  /// size-constrained cases (badges, gauge readouts) -- it makes font size a
  /// function of string length, so siblings disagree.
  ComponentConfig &with_autofit() {
    font_size_explicitly_set = false;
    font_size_is_default = false;
    return *this;
  }

  // Off by default.
  void warn_if_off_the_type_scale(Size s) const {
    if (!imm::UIStylingDefaults::get().get_validation_config()
             .enforce_font_size_tiers)
      return;
    const auto &sizing = imm::ThemeDefaults::get().theme.font_sizing;
    for (const auto tier : {FontSizing::Tier::Small, FontSizing::Tier::Medium,
                            FontSizing::Tier::Large, FontSizing::Tier::XL}) {
      if (std::fabs(h720(sizing.get(tier)).value - s.value) < 0.001f)
        return;
    }
    warn_once(static_cast<int>(s.value * 100.f),
              "font size {} is not one of the Small/Medium/Large/XL tiers. "
              "Use with_font_size(FontSize::...) so the scale stays a scale.",
              s.value);
  }

  /// Set the font size from a FontSize tier (Small/Medium/Large/XL).
  /// Resolves the pixel size from the theme's FontSizing at call time.
  /// Example: .with_font_size(FontSize::Large)
  ComponentConfig &with_font_size(FontSize tier) {
    auto &theme = imm::ThemeDefaults::get().theme;
    const float base_pixels = theme.font_sizing.get(tier);
    font_size = h720(base_pixels);
    font_size.adaptive_pixels = base_pixels;
    font_size_explicitly_set = true;
    font_size_is_default = false;
    return *this;
  }

  /// Take a whole tier of type: the theme's size for it plus its weight,
  /// em tracking and leading, all from Theme::font_tiers. Resolved at
  /// call time, the way with_font_size(FontSize) already resolves size,
  /// so restyling the theme restyles configs built after it. A later
  /// with_font_weight/with_letter_spacing/with_line_height still wins
  /// for the one thing it names.
  /// Example: .with_font_tier(FontSize::Large)
  ComponentConfig &with_font_tier(FontSizing::Tier tier) {
    with_font_size(tier);
    const FontTier &style =
        imm::ThemeDefaults::get().theme.font_tiers.get(tier);
    font_weight = style.weight;
    if (style.tracking_em.has_value())
      with_letter_spacing_em(*style.tracking_em);
    if (style.leading > 0.f && std::isfinite(style.leading)) {
      // The line height is the font's own Size scaled, so it follows
      // the same scaling mode and zoom the glyphs do.
      Size line = font_size;
      line.value *= style.leading;
      if (line.adaptive_pixels.has_value())
        *line.adaptive_pixels *= style.leading;
      text_area_line_height = line;
    }
    return *this;
  }

  /// Absolute, and drawn above whatever contains it. The layer is relative
  /// because the parent's is not known until the element is built.
  ///
  /// Opt-in: absolute is used for full-screen underlays too, and defaulting
  /// every absolute element above its parent paints those over the content.
  ComponentConfig &with_overlay(int levels_above = 1) {
    render_layer_offset = levels_above;
    return with_absolute_position();
  }

  // TODO eventually rename this to is_absolute() instead 0
  ComponentConfig &with_absolute_position() {
    is_absolute = true;
    if (has_margin()) {
      log_warn("with_absolute_position() used with margins. "
               "For absolute elements, margins are position offsets only "
               "(they don't shrink the element). Consider using "
               "with_translate() for clearer intent.");
    }
    return *this;
  }
  ComponentConfig &with_absolute_position(float x, float y) {
    return with_absolute_position().with_translate(x, y);
  }
  ComponentConfig &with_absolute_position(Size x, Size y) {
    return with_absolute_position().with_translate(x, y);
  }
  ComponentConfig &with_absolute_position(AbsoluteAnchor anchor, Size x,
                                          Size y) {
    absolute_anchor = anchor;
    return with_absolute_position(x, y);
  }
  ComponentConfig &with_absolute_position(AbsoluteAnchor anchor, float x,
                                          float y) {
    return with_absolute_position(anchor, pixels(x), pixels(y));
  }
  // Centered in the parent's content box, optionally shifted by (x, y). The
  // solver does this after the element's own size is final, so it works for a
  // children()-sized panel whose size nobody knows when the config is written
  // -- the case that used to force callers into measuring by hand or reaching
  // for a modal they didn't want.
  ComponentConfig &with_absolute_center(Size x, Size y) {
    return with_absolute_position(AbsoluteAnchor::Center, x, y);
  }
  ComponentConfig &with_absolute_center(float x, float y) {
    return with_absolute_center(pixels(x), pixels(y));
  }
  ComponentConfig &with_absolute_center() {
    return with_absolute_center(0.f, 0.f);
  }
  // The supported explicit-rect path for screens whose geometry already
  // exists (an SVG, a legacy absolute layout, a design export). The rect is
  // in immediate-parent pixels -- screen pixels under the UI root -- and it
  // is the whole placement: absolute position, fixed size, and no margin
  // left to offset it. Composite controls keep arranging their own insides,
  // so slider/checkbox/dropdown can take this directly instead of each game
  // rediscovering the same three-call wrapping.
  ComponentConfig &with_rect(RectangleType rect) {
    margin = Margin{};
    // An anchor left on a reused config isn't part of the rect either.
    absolute_anchor = AbsoluteAnchor::LeadingTop;
    return with_size(ComponentSize{pixels(rect.width), pixels(rect.height)})
        .with_absolute_position(rect.x, rect.y);
  }
  ComponentConfig &with_rect(float x, float y, float width, float height) {
    return with_rect(RectangleType{x, y, width, height});
  }
  ComponentConfig &with_internal(bool internal = true) {
    is_internal = internal;
    return *this;
  }

  ComponentConfig &with_texture(const TextureConfig &tex_cfg) {
    texture_config = tex_cfg;
    return *this;
  }
  ComponentConfig &
  with_texture(texture_manager::Texture texture,
               texture_manager::HasTexture::Alignment alignment =
                   texture_manager::HasTexture::Alignment::None) {
    texture_config = TextureConfig{texture, alignment};
    return *this;
  }

  ComponentConfig &
  with_image_alignment(texture_manager::HasTexture::Alignment alignment) {
    image_alignment = alignment;
    return *this;
  }

  ComponentConfig &with_image_tint(Color tint) {
    image_tint = tint;
    return *this;
  }

  ComponentConfig &with_image_filter(int filter) {
    image_filter = filter;
    return *this;
  }

  // Shadow configuration methods
  ComponentConfig &with_shadow(const Shadow &shadow) {
    shadow_config = shadow;
    return *this;
  }

  ComponentConfig &with_shadow(ShadowStyle style, float offset_x = 4.0f,
                               float offset_y = 4.0f, float blur = 8.0f,
                               Color color = Color{0, 0, 0, 80}) {
    // Gaussian reads `blur` as a CSS blur radius; the layered styles keep
    // the total spread they always took here.
    shadow_config = style == ShadowStyle::Gaussian
                        ? Shadow::gaussian(offset_x, offset_y, blur, color)
                        : Shadow{style, offset_x, offset_y, blur, color};
    return *this;
  }

  ComponentConfig &with_hard_shadow(float offset_x = 4.0f,
                                    float offset_y = 4.0f,
                                    Color color = Color{0, 0, 0, 120}) {
    shadow_config = Shadow::hard(offset_x, offset_y, color);
    return *this;
  }

  ComponentConfig &with_soft_shadow(float offset_x = 4.0f,
                                    float offset_y = 6.0f,
                                    float layered_spread = 12.0f,
                                    Color color = Color{0, 0, 0, 60}) {
    shadow_config = Shadow::soft(offset_x, offset_y, layered_spread, color);
    return *this;
  }

  // One blurred mask at the token's own number: a CSS/Figma blur radius, so
  // blur 11, spread 0 and blur 11, spread 2 are different shadows rather
  // than two tunings of the same rectangles.
  ComponentConfig &with_gaussian_shadow(float offset_x = 4.0f,
                                        float offset_y = 6.0f,
                                        float blur_radius = 12.0f,
                                        Color color = Color{0, 0, 0, 60},
                                        float spread = 0.0f) {
    shadow_config =
        Shadow::gaussian(offset_x, offset_y, blur_radius, color, spread);
    return *this;
  }
  ComponentConfig &with_gaussian_shadow_sigma(float offset_x, float offset_y,
                                              float blur_sigma, Color color,
                                              float spread = 0.0f) {
    shadow_config = Shadow::gaussian_sigma(offset_x, offset_y, blur_sigma,
                                           color, spread);
    return *this;
  }

  ComponentConfig &with_glow(Color color, float radius = 12.f) {
    glow_config = Glow{radius, color};
    return *this;
  }

  ComponentConfig &with_glow(const Glow &g) {
    glow_config = g;
    return *this;
  }

  // Text stroke/outline configuration methods
  ComponentConfig &with_text_stroke(const TextStroke &stroke) {
    text_stroke_config = stroke;
    return *this;
  }

  ComponentConfig &with_text_stroke(Color color, float thickness = 2.0f) {
    text_stroke_config = TextStroke{color, thickness};
    return *this;
  }

  bool has_text_stroke() const {
    return text_stroke_config.has_value() && text_stroke_config->has_stroke();
  }

  // Text drop shadow configuration methods
  ComponentConfig &with_text_shadow(const TextShadow &shadow) {
    text_shadow_config = shadow;
    return *this;
  }

  ComponentConfig &with_text_shadow(Color color, float offset_x = 2.0f,
                                    float offset_y = 2.0f) {
    text_shadow_config = TextShadow{color, offset_x, offset_y};
    return *this;
  }

  // Blurred, not just fainter: blur is a Gaussian standard deviation in
  // logical pixels.
  ComponentConfig &with_soft_text_shadow(float offset_x = 2.0f,
                                         float offset_y = 2.0f,
                                         float blur = 4.0f) {
    text_shadow_config = TextShadow::soft(offset_x, offset_y, blur);
    return *this;
  }

  ComponentConfig &with_hard_text_shadow(float offset_x = 2.0f,
                                         float offset_y = 2.0f) {
    text_shadow_config = TextShadow::hard(offset_x, offset_y);
    return *this;
  }

  bool has_text_shadow() const {
    return text_shadow_config.has_value() && text_shadow_config->has_shadow();
  }

  // Squeeze, blurred shadow, gradient fill and chromatic fringing for a
  // label, in one TextEffects. The squeeze changes measurement everywhere
  // it matters; the rest paints past the text without moving it. A shadow
  // here wins over with_text_shadow(), and the older call still composes
  // when this config carries no shadow of its own.
  ComponentConfig &with_text_effects(const TextEffects &effects) {
    text_effects_config = effects;
    return *this;
  }
  /// Lean the glyphs without leaning the box. Negative is the italic
  /// direction.
  ComponentConfig &with_label_skew(float degrees) {
    TextEffects effects = text_effects_config.value_or(TextEffects{});
    effects.skew_x = degrees;
    text_effects_config = effects;
    return *this;
  }

  TextEffects text_effects() const {
    TextEffects out = text_effects_config.value_or(TextEffects{});
    if (!out.shadow.has_value())
      out.shadow = text_shadow_config;
    return out;
  }

  // Nine-slice border configuration methods
  ComponentConfig &with_nine_slice_border(const NineSliceBorder &nine_slice) {
    nine_slice_config = nine_slice;
    return *this;
  }

  ComponentConfig &
  with_nine_slice_border(texture_manager::Texture texture, int slice_size = 16,
                         Color tint = Color{255, 255, 255, 255}) {
    nine_slice_config = NineSliceBorder::uniform(texture, slice_size, tint);
    return *this;
  }

  ComponentConfig &
  with_nine_slice_border(texture_manager::Texture texture, int left, int top,
                         int right, int bottom,
                         Color tint = Color{255, 255, 255, 255}) {
    nine_slice_config =
        NineSliceBorder::custom(texture, left, top, right, bottom, tint);
    return *this;
  }

  bool has_nine_slice() const { return nine_slice_config.has_value(); }
  bool has_icon() const {
    return static_cast<bool>(icon_draw) ||
           (icon_texture.has_value() && icon_source_rect.has_value());
  }
  bool has_button_variant_override() const {
    return button_variant != ButtonVariant::Filled;
  }

  bool has_padding() const {
    return padding.top.value > 0 || padding.left.value > 0 ||
           padding.bottom.value > 0 || padding.right.value > 0;
  }
  bool has_margin() const {
    return margin.top.value > 0 || margin.left.value > 0 ||
           margin.bottom.value > 0 || margin.right.value > 0;
  }
  bool has_size_override() const { return !size.is_default; }
  bool has_label_alignment_override() const {
    return label_alignment != TextAlignment::None;
  }
  bool has_any_rounded_corners() const { return rounded_corners.has_value(); }
  bool has_font_override() const {
    return font_name != UIComponent::UNSET_FONT;
  }
  bool has_font_size_override() const { return font_size_explicitly_set; }
  bool has_text_color_override() const {
    return text_color_usage != Theme::Usage::Default ||
           custom_text_color.has_value();
  }
  bool has_texture() const { return texture_config.has_value(); }
  bool has_image_alignment() const { return image_alignment.has_value(); }
  bool has_shadow() const { return shadow_config.has_value(); }
  bool has_glow() const { return glow_config.has_value(); }
  bool has_border() const { return border_config.has_value(); }
  bool has_bevel() const {
    return bevel_config.has_value() && bevel_config->has_bevel();
  }
  bool is_disabled() const { return disabled; }
  bool is_hidden() const { return hidden; }
  bool skips_when_tabbing() const { return skip_when_tabbing; }
  bool is_focus_scope() const { return focus_scope; }
  bool is_focus_group() const { return focus_group; }
  bool selects_on_focus() const { return select_on_focus; }
  bool has_click_activation_override() const {
    return click_activation != ClickActivationMode::Default;
  }

  // Resolve the effective background color from color_usage / custom_color.
  // Falls back to Primary if no usage is set.
  Color resolve_background_color(const Theme &theme) const {
    if (disabled && disabled_background.has_value())
      return disabled_background.value();
    if (color_usage == Theme::Usage::Custom && custom_color.has_value()) {
      // Matches the live path in component_init.h; this one only feeds variants.
      return disabled ? theme.disabled_variant(custom_color.value())
                      : custom_color.value();
    }
    Theme::Usage usage =
        Theme::is_valid(color_usage) ? color_usage : Theme::Usage::Primary;
    return theme.from_usage(usage, disabled);
  }

  ComponentConfig &apply_automatic_defaults() {
    if (!has_padding() && !padding_explicitly_set) {
      padding = Padding{.top = DefaultSpacing::medium(),
                        .left = DefaultSpacing::medium(),
                        .bottom = DefaultSpacing::medium(),
                        .right = DefaultSpacing::medium()};
    }
    if (!has_margin()) {
      margin = Margin{.top = DefaultSpacing::small(),
                      .left = DefaultSpacing::small(),
                      .bottom = DefaultSpacing::small(),
                      .right = DefaultSpacing::small()};
    }
    if (!has_font_override()) {
      font_size = TypographyScale::base();
    }
    return *this;
  }

  ComponentConfig &apply_overrides_from(const ComponentConfig &overrides) {
    ComponentConfig &merged = *this;

    if (overrides.has_padding() || overrides.padding_explicitly_set) {
      merged.padding = overrides.padding;
      merged.padding_is_default = overrides.padding_is_default;
      merged.padding_explicitly_set = overrides.padding_explicitly_set;
    }
    if (overrides.has_margin())
      merged.margin = overrides.margin;
    if (overrides.has_size_override())
      merged.size = overrides.size;

    if (overrides.color_usage != Theme::Usage::Default) {
      merged.color_usage = overrides.color_usage;
      merged.custom_color = overrides.custom_color;
    }

    // Text color overrides
    if (overrides.text_color_usage != Theme::Usage::Default) {
      merged.text_color_usage = overrides.text_color_usage;
      merged.custom_text_color = overrides.custom_text_color;
    }

    if (overrides.has_label_alignment_override())
      merged.label_alignment = overrides.label_alignment;

    if (!overrides.label.empty()) {
      if (merged.label != overrides.label) merged.label = overrides.label;
      merged.rich_label = overrides.rich_label;
    }

    if (overrides.has_any_rounded_corners())
      merged.rounded_corners = overrides.rounded_corners;
    // The radius spellings as a group: whichever the override named wins,
    // and the others go, or a merged config carries two answers.
    if (overrides.corner_radii.has_value()) {
      merged.corner_radii = overrides.corner_radii;
      merged.corner_radius.reset();
      merged.roundness.reset();
    } else if (overrides.corner_radius.has_value()) {
      merged.corner_radii.reset();
      merged.roundness.reset();
      merged.corner_radius = overrides.corner_radius;
    } else if (overrides.roundness.has_value()) {
      merged.corner_radii.reset();
      merged.corner_radius.reset();
      merged.roundness = overrides.roundness;
    }
    if (overrides.corner_curve.has_value())
      merged.corner_curve = overrides.corner_curve;

    if (overrides.is_disabled())
      merged.disabled = overrides.disabled;
    if (overrides.disabled_background.has_value())
      merged.disabled_background = overrides.disabled_background;
    if (overrides.disabled_text_color.has_value())
      merged.disabled_text_color = overrides.disabled_text_color;
    if (overrides.is_hidden())
      merged.hidden = overrides.hidden;
    if (overrides.skips_when_tabbing())
      merged.skip_when_tabbing = overrides.skip_when_tabbing;
    if (overrides.is_focus_scope())
      merged.focus_scope = true;
    if (overrides.is_focus_group())
      merged.focus_group = true;
    if (overrides.focus_ring_offset.has_value())
      merged.focus_ring_offset = overrides.focus_ring_offset;
    if (overrides.focus_ring_thickness.has_value())
      merged.focus_ring_thickness = overrides.focus_ring_thickness;
    if (overrides.focus_ring_dotted.has_value())
      merged.focus_ring_dotted = overrides.focus_ring_dotted;
    if (overrides.hit_expand.has_value())
      merged.hit_expand = overrides.hit_expand;
    if (overrides.focus_ring_style.has_value())
      merged.focus_ring_style = overrides.focus_ring_style;
    // Only when asked for: an unconditional copy would clear a base config's
    // opt-out every time it is overridden.
    if (overrides.ignore_pointer_events)
      merged.ignore_pointer_events = true;
    if (overrides.inert)
      merged.inert = true;
    if (overrides.draw_only)
      merged.draw_only = true;
    if (!overrides.takes_focus)
      merged.takes_focus = false;
    if (overrides.hoverable)
      merged.hoverable = true;
    if (overrides.pseudo_locale_exempt)
      merged.pseudo_locale_exempt = true;
    if (overrides.selects_on_focus())
      merged.select_on_focus = overrides.select_on_focus;
    if (!overrides.shortcuts.empty())
      merged.shortcuts = overrides.shortcuts;
    if (overrides.has_click_activation_override())
      merged.click_activation = overrides.click_activation;

    if (overrides.has_font_override()) {
      if (merged.font_name != overrides.font_name) merged.font_name = overrides.font_name;
    }
    if (overrides.font_weight != colors::FontWeight::Regular) {
      merged.font_weight = overrides.font_weight;
    }
    if (overrides.has_font_override() || overrides.has_font_size_override()) {
      merged.font_size = overrides.font_size;
      merged.font_size_explicitly_set = overrides.font_size_explicitly_set;
      merged.font_size_is_default = overrides.font_size_is_default;
    }

    if (overrides.has_texture())
      merged.texture_config = overrides.texture_config;
    if (overrides.image_tint.has_value())
      merged.image_tint = overrides.image_tint;
    if (overrides.has_image_alignment())
      merged.image_alignment = overrides.image_alignment;
    if (overrides.image_filter.has_value())
      merged.image_filter = overrides.image_filter;

    if (overrides.is_absolute)
      merged.is_absolute = overrides.is_absolute;
    if (overrides.absolute_anchor != AbsoluteAnchor::LeadingTop)
      merged.absolute_anchor = overrides.absolute_anchor;
    if (overrides.flex_direction_is_explicit ||
        overrides.flex_direction != FlexDirection::Column) {
      merged.flex_direction = overrides.flex_direction;
      merged.flex_direction_is_explicit =
          overrides.flex_direction_is_explicit;
    }
    if (overrides.render_layer != 0)
      merged.render_layer = overrides.render_layer;
    if (overrides.render_layer_offset != 0)
      merged.render_layer_offset = overrides.render_layer_offset;
    if (overrides.order != 0)
      merged.order = overrides.order;
    if (overrides.world_anchor.has_value())
      merged.world_anchor = overrides.world_anchor;
    if (!overrides.tooltip_text.empty()) {
      if (merged.tooltip_text != overrides.tooltip_text) merged.tooltip_text = overrides.tooltip_text;
      merged.tooltip_delay = overrides.tooltip_delay;
      merged.tooltip_placement = overrides.tooltip_placement;
      merged.tooltip_font_size = overrides.tooltip_font_size;
      merged.tooltip_padding = overrides.tooltip_padding;
      merged.tooltip_gap = overrides.tooltip_gap;
    }
    // Outside the text block: a style-only override is the usual way to
    // restyle a config that already carries its tooltip.
    if (overrides.tooltip_style.has_value())
      merged.tooltip_style = overrides.tooltip_style;
    if (!overrides.debug_name.empty())
if (merged.debug_name != overrides.debug_name) merged.debug_name = overrides.debug_name;
    if (overrides.has_accessible_override())
      merged.accessible = overrides.accessible;

    // Flexbox alignment properties
    if (overrides.justify_content != JustifyContent::FlexStart)
      merged.justify_content = overrides.justify_content;
    if (overrides.align_items != AlignItems::FlexStart)
      merged.align_items = overrides.align_items;
    if (overrides.self_align != SelfAlign::Auto)
      merged.self_align = overrides.self_align;
    if (overrides.flex_wrap != FlexWrap::NoWrap)
      merged.flex_wrap = overrides.flex_wrap;
    if (overrides.debug_wrap)
      merged.debug_wrap = overrides.debug_wrap;

    // Visual modifiers. These were missing, so anything with a registered
    // styling default silently lost its opacity, transform, gap, border,
    // shadows and custom draw callbacks.
    if (overrides.opacity != 1.0f)
      merged.opacity = overrides.opacity;
    if (overrides.scale != 1.0f)
      merged.scale = overrides.scale;
    if (overrides.scale_x != 1.0f)
      merged.scale_x = overrides.scale_x;
    if (overrides.scale_y != 1.0f)
      merged.scale_y = overrides.scale_y;
    if (overrides.skew_x != 0.0f)
      merged.skew_x = overrides.skew_x;
    if (overrides.skew_y != 0.0f)
      merged.skew_y = overrides.skew_y;
    if (overrides.rotate_x != 0.0f)
      merged.rotate_x = overrides.rotate_x;
    if (overrides.rotate_y != 0.0f)
      merged.rotate_y = overrides.rotate_y;
    if (overrides.perspective != 0.0f)
      merged.perspective = overrides.perspective;
    if (overrides.clip_inset.has_value())
      merged.clip_inset = overrides.clip_inset;
    if (overrides.rotation != 0.0f)
      merged.rotation = overrides.rotation;
    if (overrides.perspective_record.has_value()) {
      merged.perspective_record = overrides.perspective_record;
      merged.rotate_x = overrides.rotate_x;
      merged.rotate_y = overrides.rotate_y;
      merged.perspective = overrides.perspective;
    }
    if (overrides.translate_x.value != 0.0f)
      merged.translate_x = overrides.translate_x;
    if (overrides.translate_y.value != 0.0f)
      merged.translate_y = overrides.translate_y;
    if (overrides.flex_gap.value != 0.0f)
      merged.flex_gap = overrides.flex_gap;
    if (overrides.border_config.has_value())
      merged.border_config = overrides.border_config;
    if (overrides.shadow_config.has_value())
      merged.shadow_config = overrides.shadow_config;
    if (overrides.glow_config.has_value())
      merged.glow_config = overrides.glow_config;
    if (overrides.text_shadow_config.has_value())
      merged.text_shadow_config = overrides.text_shadow_config;
    if (overrides.text_effects_config.has_value())
      merged.text_effects_config = overrides.text_effects_config;
    if (overrides.on_draw_bg)
      merged.on_draw_bg = overrides.on_draw_bg;
    if (overrides.on_draw_fg)
      merged.on_draw_fg = overrides.on_draw_fg;
    if (overrides.on_draw_over)
      merged.on_draw_over = overrides.on_draw_over;
    if (overrides.on_submit)
      merged.on_submit = overrides.on_submit;
    if (overrides.gradient.has_value())
      merged.gradient = overrides.gradient;
    // Lines replace across layers rather than piling up: a caller naming
    // any has said what this widget's strokes are, defaults included.
    if (!overrides.lines.empty())
      merged.lines = overrides.lines;
    if (!overrides.paths.empty())
      merged.paths = overrides.paths;

    // Size constraints
    if (overrides.min_width.dim != Dim::None)
      merged.min_width = overrides.min_width;
    if (overrides.max_width.dim != Dim::None)
      merged.max_width = overrides.max_width;
    if (overrides.min_height.dim != Dim::None)
      merged.min_height = overrides.min_height;
    if (overrides.max_height.dim != Dim::None)
      merged.max_height = overrides.max_height;

    // Clipping, overflow and scaling
    if (overrides.clip_children)
      merged.clip_children = true;
    if (overrides.rotated_clip)
      merged.rotated_clip = true;
    if (overrides.clip_path.has_value())
      merged.clip_path = overrides.clip_path;
    if (overrides.draggable_children)
      merged.draggable_children = true;
    if (overrides.drag_listener) {
      merged.drag_listener = true;
      if (overrides.on_drag)
        merged.on_drag = overrides.on_drag;
      if (overrides.drag_threshold_px.has_value())
        merged.drag_threshold_px = overrides.drag_threshold_px;
    }
    if (!overrides.drag_group_id.empty())
      merged.drag_group_id = overrides.drag_group_id;
    if (overrides.drag_accept_from.has_value())
      merged.drag_accept_from = overrides.drag_accept_from;
    if (overrides.drag_motion.has_value())
      merged.drag_motion = overrides.drag_motion;
    if (overrides.draggable_tabs)
      merged.draggable_tabs = true;
    if (overrides.scaling_mode.has_value())
      merged.scaling_mode = overrides.scaling_mode;
    if (overrides.overflow_x != Overflow::Visible)
      merged.overflow_x = overrides.overflow_x;
    if (overrides.overflow_y != Overflow::Visible)
      merged.overflow_y = overrides.overflow_y;
    if (overrides.scrollbar_gutter)
      merged.scrollbar_gutter = true;
    if (overrides.scrollbar_style.has_value())
      merged.scrollbar_style = overrides.scrollbar_style;
    if (overrides.scroll_marks.has_value())
      merged.scroll_marks = overrides.scroll_marks;
    if (overrides.scrollbar_visibility.has_value())
      merged.scrollbar_visibility = overrides.scrollbar_visibility;
    merged.scroll_options.merge_from(overrides.scroll_options);

    // Colour and corner detail
    if (overrides.hover_color.has_value())
      merged.hover_color = overrides.hover_color;
    if (overrides.pressed_color.has_value())
      merged.pressed_color = overrides.pressed_color;
    if (overrides.skip_hover_override.has_value())
      merged.skip_hover_override = overrides.skip_hover_override;
    if (overrides.bg_inset.has_value())
      merged.bg_inset = overrides.bg_inset;
    // Defaults true, so only a caller turning it off can be detected.
    if (!overrides.auto_text_color)
      merged.auto_text_color = false;
    if (overrides.segments.has_value())
      merged.segments = overrides.segments;
    if (overrides.bevel_config.has_value())
      merged.bevel_config = overrides.bevel_config;
    // Per slot, so an override naming only the pressed edge doesn't drop
    // the base config's hover one.
    if (overrides.state_edges) {
      StateEdges &edges = merged.state_edges_for_write();
      const StateEdges &from = *overrides.state_edges;
      if (from.hover_border) edges.hover_border = from.hover_border;
      if (from.pressed_border) edges.pressed_border = from.pressed_border;
      if (from.hover_bevel) edges.hover_bevel = from.hover_bevel;
      if (from.pressed_bevel) edges.pressed_bevel = from.pressed_bevel;
    }
    if (overrides.nine_slice_config.has_value())
      merged.nine_slice_config = overrides.nine_slice_config;

    // Text detail
    if (overrides.text_overflow != TextOverflow::Clip)
      merged.text_overflow = overrides.text_overflow;
    if (overrides.letter_spacing.has_value()) {
      merged.letter_spacing = overrides.letter_spacing;
      merged.letter_spacing_em.reset();
    }
    if (overrides.letter_spacing_em.has_value()) {
      merged.letter_spacing_em = overrides.letter_spacing_em;
      merged.letter_spacing.reset();
    }
    if (overrides.tabular_numbers.has_value())
      merged.tabular_numbers = overrides.tabular_numbers;
    if (overrides.text_inset.has_value())
      merged.text_inset = overrides.text_inset;
    if (overrides.text_x_offset != 0.f || overrides.text_y_offset != 0.f) {
      merged.text_x_offset = overrides.text_x_offset;
      merged.text_y_offset = overrides.text_y_offset;
    }
    if (overrides.text_stroke_config.has_value())
      merged.text_stroke_config = overrides.text_stroke_config;
    if (!overrides.styled_label.empty())
      if (merged.styled_label != overrides.styled_label) merged.styled_label = overrides.styled_label;
    if (overrides.label_meta.has_value())
      merged.label_meta = overrides.label_meta;

    // Interaction
    if (overrides.cursor_type.has_value())
      merged.cursor_type = overrides.cursor_type;
    if (overrides.consumes_directional_input)
      merged.consumes_directional_input = true;
    if (overrides.skip_grid_snap)
      merged.skip_grid_snap = true;
    if (overrides.is_internal)
      merged.is_internal = true;

    // Text input and text area
    if (overrides.mask_char.has_value())
      merged.mask_char = overrides.mask_char;
    if (overrides.max_length.has_value())
      merged.max_length = overrides.max_length;
    if (overrides.text_readonly)
      merged.text_readonly = true;
    if (overrides.text_selectable)
      merged.text_selectable = true;
    if (overrides.text_copy_disabled)
      merged.text_copy_disabled = true;
    if (overrides.text_cut_disabled)
      merged.text_cut_disabled = true;
    if (overrides.text_paste_disabled)
      merged.text_paste_disabled = true;
    if (!overrides.text_escape_blurs)
      merged.text_escape_blurs = false;
    if (overrides.text_caret_on_replace != CaretOnReplace::Keep)
      merged.text_caret_on_replace = overrides.text_caret_on_replace;
    if (!overrides.placeholder.empty())
      if (merged.placeholder != overrides.placeholder) merged.placeholder = overrides.placeholder;
    if (overrides.placeholder_color.has_value())
      merged.placeholder_color = overrides.placeholder_color;
    if (overrides.text_caret_color.has_value())
      merged.text_caret_color = overrides.text_caret_color;
    if (overrides.text_caret_width.has_value())
      merged.text_caret_width = overrides.text_caret_width;
    if (overrides.text_selection_color.has_value())
      merged.text_selection_color = overrides.text_selection_color;
    if (overrides.text_focus_border.has_value())
      merged.text_focus_border = overrides.text_focus_border;
    if (overrides.text_area_line_height.has_value())
      merged.text_area_line_height = overrides.text_area_line_height;
    // Defaults true; see auto_text_color.
    if (!overrides.text_area_word_wrap)
      merged.text_area_word_wrap = false;
    if (overrides.text_area_max_lines != 0)
      merged.text_area_max_lines = overrides.text_area_max_lines;
    if (overrides.text_area_auto_grow)
      merged.text_area_auto_grow = true;
    if (overrides.text_area_submit_on_enter)
      merged.text_area_submit_on_enter = true;
    if (overrides.text_area_single_line)
      merged.text_area_single_line = true;
    if (overrides.text_multiline)
      merged.text_multiline = true;
    if (overrides.virtual_list_overscan != VIRTUAL_LIST_OVERSCAN_DEFAULT)
      merged.virtual_list_overscan = overrides.virtual_list_overscan;

    // Indicator glyphs
    if (overrides.checkbox_checked_indicator.has_value())
      if (merged.checkbox_checked_indicator != overrides.checkbox_checked_indicator) merged.checkbox_checked_indicator = overrides.checkbox_checked_indicator;
    if (overrides.checkbox_unchecked_indicator.has_value())
      if (merged.checkbox_unchecked_indicator != overrides.checkbox_unchecked_indicator)
        merged.checkbox_unchecked_indicator = overrides.checkbox_unchecked_indicator;
    if (overrides.slider_style.has_value())
      merged.slider_style = overrides.slider_style;
    if (overrides.toggle_style.has_value())
      merged.toggle_style = overrides.toggle_style;
    if (overrides.segmented_style.has_value())
      merged.segmented_style = overrides.segmented_style;
    if (overrides.slider_keys.has_value())
      merged.slider_keys = overrides.slider_keys;
    if (overrides.radio_style.has_value())
      merged.radio_style = overrides.radio_style;
    if (overrides.checkbox_mark_style.has_value())
      merged.checkbox_mark_style = overrides.checkbox_mark_style;
    if (overrides.dropdown_chevron.has_value())
      merged.dropdown_chevron = overrides.dropdown_chevron;
    if (!overrides.debug_name_prefix.empty())
      merged.debug_name_prefix = overrides.debug_name_prefix;
    if (overrides.slider_fixed_thumb.has_value())
      merged.slider_fixed_thumb = overrides.slider_fixed_thumb;
    if (overrides.toggle_on_indicator.has_value())
      if (merged.toggle_on_indicator != overrides.toggle_on_indicator) merged.toggle_on_indicator = overrides.toggle_on_indicator;
    if (overrides.toggle_off_indicator.has_value())
      if (merged.toggle_off_indicator != overrides.toggle_off_indicator) merged.toggle_off_indicator = overrides.toggle_off_indicator;
    if (overrides.dropdown_open_indicator.has_value())
      if (merged.dropdown_open_indicator != overrides.dropdown_open_indicator) merged.dropdown_open_indicator = overrides.dropdown_open_indicator;
    if (overrides.dropdown_closed_indicator.has_value())
      if (merged.dropdown_closed_indicator != overrides.dropdown_closed_indicator) merged.dropdown_closed_indicator = overrides.dropdown_closed_indicator;
    if (overrides.dropdown_max_visible_rows != 0)
      merged.dropdown_max_visible_rows = overrides.dropdown_max_visible_rows;
    if (overrides.dropdown_label_width.has_value())
      merged.dropdown_label_width = overrides.dropdown_label_width;
    if (overrides.widget_motion)
      merged.widget_motion = true;
    if (overrides.toggle_row_target)
      merged.toggle_row_target = true;

    // Button and icon
    if (overrides.button_variant != ButtonVariant::Filled)
      merged.button_variant = overrides.button_variant;
    if (overrides.icon_texture.has_value())
      merged.icon_texture = overrides.icon_texture;
    if (overrides.icon_source_rect.has_value())
      merged.icon_source_rect = overrides.icon_source_rect;
    if (overrides.icon_position != IconPosition::Left)
      merged.icon_position = overrides.icon_position;
    if (overrides.icon_size.has_value())
      merged.icon_size = overrides.icon_size;
    if (overrides.icon_draw)
      merged.icon_draw = overrides.icon_draw;

    if (!overrides.extensions.empty())
      merged.extensions = overrides.extensions;
    if (overrides.unit_motion.has_value())
      merged.unit_motion = overrides.unit_motion;
    if (overrides.blur != 0.f)
      merged.blur = overrides.blur;
    if (overrides.backdrop_blur.has_value())
      merged.backdrop_blur = overrides.backdrop_blur;
    if (overrides.shader) {
      merged.shader = overrides.shader;
      merged.element_shader = overrides.element_shader;
    }
    if (overrides.blend_mode.has_value())
      merged.blend_mode = overrides.blend_mode;
    if (overrides.origin_x != 0.5f || overrides.origin_y != 0.5f) {
      merged.origin_x = overrides.origin_x;
      merged.origin_y = overrides.origin_y;
    }

    if (merged.perspective_record) {
      // The modifiers are authoritative; a later rotate or origin
      // override must not leave the declared-tilt record behind.
      merged.perspective_record->rotate_x_deg = merged.rotate_x;
      merged.perspective_record->rotate_y_deg = merged.rotate_y;
      merged.perspective_record->distance = merged.perspective;
      merged.perspective_record->origin_x = merged.origin_x;
      merged.perspective_record->origin_y = merged.origin_y;
    }

    // TODO: this list is hand-maintained, so a field added to ComponentConfig
    // is dropped here until someone notices. 43 of 86 were, for long enough
    // that a downstream slide-in silently did nothing. Replace it with a
    // set-flag per field, written by the with_* setters, so the merge is a
    // loop over flags and a new field cannot be forgotten.
    // config_size_test guards the list until then.
    return *this;
  }

  ComponentConfig apply_overrides(const ComponentConfig &overrides) const {
    ComponentConfig merged = *this;
    merged.apply_overrides_from(overrides);
    return merged;
  }

  // Static method to create inheritable config from parent
  static ComponentConfig inherit_from(const ComponentConfig &parent,
                                      std::string_view debug_name = "") {
    ComponentConfig result;
    result.with_debug_name(debug_name).apply_inheritable_from(parent);
    return result;
  }

  // Copies only inheritable fields from parent into this config
  ComponentConfig &apply_inheritable_from(const ComponentConfig &parent) {
    label_alignment = parent.label_alignment;
    disabled = parent.disabled;
    hidden = parent.hidden;
    skip_when_tabbing = parent.skip_when_tabbing;
    select_on_focus = parent.select_on_focus;
    click_activation = parent.click_activation;
    if (font_name != parent.font_name) font_name = parent.font_name;
    font_weight = parent.font_weight;
    font_size = parent.font_size;
    font_size_explicitly_set = parent.font_size_explicitly_set;
    font_size_is_default = parent.font_size_is_default;
    letter_spacing = parent.letter_spacing;
    letter_spacing_em = parent.letter_spacing_em;
    tabular_numbers = parent.tabular_numbers;
    if (parent.text_focus_border.has_value())
      text_focus_border = parent.text_focus_border;
    is_internal = parent.is_internal;
    // Only when the caller actually set one, so untouched configs keep their
    // theme defaults; without this a custom colour on a composite was accepted
    // and silently dropped.
    if (parent.custom_color.has_value()) {
      color_usage = parent.color_usage;
      custom_color = parent.custom_color;
    }
    if (parent.custom_text_color.has_value()) {
      text_color_usage = parent.text_color_usage;
      custom_text_color = parent.custom_text_color;
      auto_text_color = parent.auto_text_color;
    }
    if (parent.placeholder_color.has_value())
      placeholder_color = parent.placeholder_color;
    if (parent.text_caret_color.has_value())
      text_caret_color = parent.text_caret_color;
    if (parent.text_caret_width.has_value())
      text_caret_width = parent.text_caret_width;
    if (parent.text_selection_color.has_value())
      text_selection_color = parent.text_selection_color;
    // Text only: a composite's label should take the caller's disabled ink,
    // while its children each have their own fill to answer for.
    if (parent.disabled_text_color.has_value())
      disabled_text_color = parent.disabled_text_color;
    // Same rule: a composite dropped the caller's edge and corner silently.
    if (parent.roundness.has_value())
      roundness = parent.roundness;
    if (parent.corner_radius.has_value())
      corner_radius = parent.corner_radius;
    if (parent.corner_radii.has_value()) {
      corner_radii = parent.corner_radii;
      roundness.reset();
      corner_radius.reset();
    }
    if (parent.corner_curve.has_value())
      corner_curve = parent.corner_curve;
    if (parent.border_config.has_value())
      border_config = parent.border_config;
    // Same rule again: a composite built from a preset dropped the target
    // the preset existed to give it.
    if (parent.hit_expand.has_value())
      hit_expand = parent.hit_expand;
    render_layer = std::max(render_layer, parent.render_layer);
    if (parent.image_tint.has_value()) image_tint = parent.image_tint;
    image_alignment = parent.image_alignment.value_or(
        texture_manager::HasTexture::Alignment::Center);
    return *this;
  }
};

struct ComponentConfigBuilder : public ComponentConfig {
  ComponentConfigBuilder() = default;
  ComponentConfigBuilder(const ComponentConfig &config)
      : ComponentConfig(config) {}

  ComponentConfig build() const { return *this; }
};

[[deprecated("Unused — will be removed in a future version")]]
inline ComponentConfig magazine_style() {
  ComponentConfig config;
  config
      .with_padding(Padding{.top = DefaultSpacing::large(),
                            .left = DefaultSpacing::large(),
                            .bottom = DefaultSpacing::large(),
                            .right = DefaultSpacing::large()})
      .with_margin(Margin{.top = DefaultSpacing::medium(),
                          .left = DefaultSpacing::medium(),
                          .bottom = DefaultSpacing::medium(),
                          .right = DefaultSpacing::medium()});
  config.font_size = TypographyScale::base();
  return config;
}

[[deprecated("Unused — will be removed in a future version")]]
inline ComponentConfig card_style() {
  ComponentConfig config;
  config
      .with_padding(Padding{.top = DefaultSpacing::medium(),
                            .left = DefaultSpacing::medium(),
                            .bottom = DefaultSpacing::medium(),
                            .right = DefaultSpacing::medium()})
      .with_margin(Margin{.top = DefaultSpacing::small(),
                          .left = DefaultSpacing::small(),
                          .bottom = DefaultSpacing::small(),
                          .right = DefaultSpacing::small()});
  config.font_size = TypographyScale::base();
  return config;
}

[[deprecated("Unused — will be removed in a future version")]]
inline ComponentConfig form_style() {
  ComponentConfig config;
  config
      .with_padding(Padding{.top = DefaultSpacing::small(),
                            .left = DefaultSpacing::medium(),
                            .bottom = DefaultSpacing::small(),
                            .right = DefaultSpacing::medium()})
      .with_margin(Margin{.top = DefaultSpacing::tiny(),
                          .left = DefaultSpacing::tiny(),
                          .bottom = DefaultSpacing::tiny(),
                          .right = DefaultSpacing::tiny()});
  config.font_size = TypographyScale::base();
  return config;
}

[[deprecated("Unused — will be removed in a future version")]]
inline ComponentConfig auto_spacing() {
  return ComponentConfig{}.apply_automatic_defaults();
}

template <typename T>
inline std::vector<const T *> extensions_all(const ComponentConfig &config) {
  std::vector<const T *> out;
  for (const std::any &ext : config.extensions)
    if (const T *p = std::any_cast<T>(&ext))
      out.push_back(p);
  return out;
}

} // namespace imm

} // namespace ui

} // namespace afterhours

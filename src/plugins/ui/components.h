#pragma once

#include <cmath>

#include "../animation/instant.h"
#include "../texture_manager.h"
#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../../vendor/magic_enum/magic_enum.hpp"
#endif
#include <algorithm>
#include <functional>
#include <magic_enum/magic_enum.hpp>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "../../drawing_helpers.h"
#include "../../ecs.h"
#include "../../logging.h"
#include "layout_types.h"
#include "theme.h"

namespace afterhours {

namespace ui {

// Type-safe angle wrapper to prevent radians/degrees confusion
// Use degrees() helper to construct: degrees(-90.0f)
struct Degrees {
  float value = 0.0f;

  constexpr Degrees() = default;
  constexpr explicit Degrees(float v) : value(v) {}

  // Implicit conversion to float for compatibility with drawing functions
  constexpr operator float() const { return value; }

  // Common angle presets
  static constexpr Degrees top() { return Degrees(-90.0f); }
  static constexpr Degrees right() { return Degrees(0.0f); }
  static constexpr Degrees bottom() { return Degrees(90.0f); }
  static constexpr Degrees left() { return Degrees(180.0f); }
};

// Helper function for cleaner syntax: degrees(-90.0f)
constexpr Degrees degrees(float v) { return Degrees(v); }

struct UIComponentDebug : BaseComponent {
  enum struct Type {
    unknown,
    custom,
    auto_label, // auto-derived from label text, not explicitly set
  } type;

  std::string name_value;

  UIComponentDebug(Type type_) : type(type_) {}
  UIComponentDebug(const std::string &name_)
      : type(Type::custom), name_value(name_) {}

  void set(const std::string &name_) {
    if (name_ == "") {
      type = Type::unknown;
      return;
    }
    type = Type::custom;
    name_value = name_;
  }

  void set_from_label(const std::string &name_) {
    type = Type::auto_label;
    name_value = name_;
  }

  std::string name() const {
    if (type == UIComponentDebug::Type::custom ||
        type == UIComponentDebug::Type::auto_label) {
      return name_value;
    }
    return std::string(magic_enum::enum_name<UIComponentDebug::Type>(type));
  }
};

struct HasClickListener : BaseComponent {
  bool down = false;
  std::function<void(Entity &)> cb;
  HasClickListener(const std::function<void(Entity &)> &callback)
      : cb(callback) {}
};

struct HasClickActivationMode : BaseComponent {
  ClickActivationMode mode = ClickActivationMode::Default;
  HasClickActivationMode() = default;
  explicit HasClickActivationMode(ClickActivationMode mode_) : mode(mode_) {}
};

struct ShortcutBinding {
  int action = -1;
  std::function<bool(Entity &)> handler;
};
struct HasShortcuts : BaseComponent {
  std::vector<ShortcutBinding> bindings;
  HasShortcuts() = default;
  explicit HasShortcuts(std::vector<ShortcutBinding> b)
      : bindings(std::move(b)) {}
  void add(int action, std::function<bool(Entity &)> handler) {
    bindings.push_back(ShortcutBinding{action, std::move(handler)});
  }
  bool dispatch(int action, Entity &self) {
    for (auto &b : bindings) {
      if (b.action != action || !b.handler)
        continue;
      if (b.handler(self))
        return true;
    }
    return false;
  }
  bool handles(int action) const {
    for (const auto &b : bindings)
      if (b.action == action && b.handler)
        return true;
    return false;
  }
};

// Invisible to hit-testing: never hot or active, the element behind is picked.
// Not with_skip_tabbing, which is keyboard focus order only.
struct IgnorePointerEvents : BaseComponent {};

struct Inert : BaseComponent {};
struct DoesNotTakeFocus : BaseComponent {};

struct Hoverable : BaseComponent {};

struct HasDragListener : BaseComponent {
  bool down = false;
  std::function<void(Entity &)> cb;
  HasDragListener(const std::function<void(Entity &)> &callback)
      : cb(callback) {}
};

struct HasLeftRightListener : BaseComponent {
  std::function<void(Entity &, int)> cb;
  HasLeftRightListener(const std::function<void(Entity &, int)> &callback)
      : cb(callback) {}
};

struct HasCheckboxState : BaseComponent {
  bool changed_since = false;
  bool on;
  HasCheckboxState(bool b) : on(b) {}
};

struct HasSliderState : BaseComponent {
  bool changed_since = false;
  float value;
  float grab_offset = 0.f; // px from handle left to grab point, set on press
  HasSliderState(float val)
      : value(std::isfinite(val) ? std::clamp(val, 0.f, 1.f) : 0.f) {}
};

// TODO: Consider unifying HasStepperState and HasDropdownState — a stepper is
// really just a dropdown variant where only the selected element is shown.
struct HasStepperState : BaseComponent {
  bool changed_since = false;
  size_t index;
  size_t num_options;
  HasStepperState(size_t idx, size_t count) : index(idx), num_options(count) {}
};

struct HasToggleSwitchState : BaseComponent {
  bool changed_since = false;
  bool on;
  float animation_progress = 0.0f; // 0.0 = off position, 1.0 = on position
  HasToggleSwitchState(bool b) : on(b), animation_progress(b ? 1.0f : 0.0f) {}
};

struct ShouldHide : BaseComponent {};
struct SkipWhenTabbing : BaseComponent {};
struct SelectOnFocus : BaseComponent {};

struct FocusClusterRoot : BaseComponent {};
struct InFocusCluster : BaseComponent {};

struct FocusScope : BaseComponent {};

struct FocusProxy : BaseComponent {
  EntityID target = -1;
};

struct HasRatingState : BaseComponent {
  std::vector<EntityID> star_ids;
  int hover_value = -1; // value the pointer would choose, -1 when away
};

struct HasTray : BaseComponent {
  int selection_index = 0;
  // Arrow steps since the widget last built. Hover moves selection_index
  // too, so a widget whose value follows arrows needs to tell them apart.
  int navigation_delta = 0;
  std::vector<EntityID> navigable_children; // rebuilt each frame
  // Opt-in: collect clickable descendants in document order rather than
  // direct children, for a widget whose stops sit inside lines. The
  // dropdown's options and rating should not change because one widget
  // needed this.
  bool navigable_descendants = false;
  // The axis arrows walk, when the layout direction is not it -- a wrapping
  // segmented control is a column of lines that still reads left to right.
  std::optional<FlexDirection> navigation_direction;

  // Key repeat timing
  float repeat_timer = 0.f;
  float repeat_delay = 0.4f;     // seconds before repeat starts
  float repeat_interval = 0.15f; // seconds between repeats
  bool was_held = false;
};

struct HasChildrenComponent : BaseComponent {
  std::vector<EntityID> children;
  std::function<void(Entity &)> on_child_add;

  HasChildrenComponent() {}

  void add_child(Entity &child) {
    children.push_back(child.id);
    if (on_child_add)
      on_child_add(child);
  }

  auto &register_on_child_add(const std::function<void(Entity &)> &cb) {
    on_child_add = cb;
    return *this;
  }
};

struct HasDropdownState : ui::HasCheckboxState {
  using Options = std::vector<std::string>;
  Options options;
  std::function<Options(HasDropdownState &)> fetch_options = nullptr;
  std::function<void(size_t)> on_option_changed = nullptr;
  size_t last_option_clicked = 0;
  bool was_open_last_frame = false;

  HasDropdownState(
      const Options &opts,
      const std::function<Options(HasDropdownState &)> fetch_opts = nullptr,
      const std::function<void(size_t)> opt_changed = nullptr)
      : HasCheckboxState(false), options(opts), fetch_options(fetch_opts),
        on_option_changed(opt_changed) {}

  HasDropdownState(const std::function<Options(HasDropdownState &)> fetch_opts)
      : HasDropdownState(fetch_opts(*this), fetch_opts, nullptr) {}

  template <size_t N>
  HasDropdownState(
      const std::array<std::string_view, N> &opts,
      const std::function<Options(HasDropdownState &)> fetch_opts = nullptr,
      const std::function<void(size_t)> opt_changed = nullptr)
      : HasDropdownState(Options(opts.begin(), opts.end()), fetch_opts,
                         opt_changed) {}

  size_t current_index() const { return last_option_clicked; }
  void set_current_index(size_t index) {
    if (!options.empty() && index >= options.size()) {
      log_error("dropdown: selection index {} out of range for {} "
                "options; clamping to {}",
                index, options.size(), options.size() - 1);
      index = options.size() - 1;
    }
    last_option_clicked = index;
  }
};

struct HasNavigationBarState : ui::HasDropdownState {
  HasNavigationBarState(const Options &opts,
                        const std::function<void(size_t)> opt_changed = nullptr)
      : HasDropdownState(opts, nullptr, opt_changed) {}

  template <size_t N>
  HasNavigationBarState(const std::array<std::string_view, N> &opts,
                        const std::function<void(size_t)> opt_changed = nullptr)
      : HasNavigationBarState(Options(opts.begin(), opts.end()), opt_changed) {}
};

struct HasRoundedCorners : BaseComponent {
  std::bitset<4> rounded_corners = std::bitset<4>().reset();
  float roundness = 0.5f; // 0.0 = sharp, 1.0 = fully rounded
  // A radius in pixels, which wins over roundness when set. roundness is a
  // fraction of the widget's short side, so one theme value is 8px on a row
  // and 180px on a full-height panel; say px when you mean px.
  std::optional<float> radius_px;
  int segments = 8; // Number of segments per corner

  auto &set(std::bitset<4> input) {
    rounded_corners = input;
    return *this;
  }
  auto &set_roundness(float r) {
    roundness = r;
    return *this;
  }
  auto &set_radius_px(std::optional<float> px) {
    radius_px = px;
    return *this;
  }
  auto &set_segments(int s) {
    segments = s;
    return *this;
  }
  auto &get() const { return rounded_corners; }
};

/// The 0..1 short-side fraction both backends draw with. A pixel radius is
/// converted against `rect` and clamped, since a radius past half the short
/// side is already a pill.
inline float resolve_roundness(const std::optional<float> &radius_px,
                               float roundness, const RectangleType &rect) {
  if (!radius_px.has_value())
    return roundness;
  const float shorter = std::min(rect.width, rect.height);
  if (shorter <= 0.f)
    return 0.f;
  return std::clamp(2.f * radius_px.value() / shorter, 0.f, 1.f);
}

struct HasImage : BaseComponent {
  afterhours::texture_manager::Texture texture;
  std::optional<afterhours::texture_manager::Rectangle> source_rect;
  afterhours::texture_manager::HasTexture::Alignment alignment =
      afterhours::texture_manager::HasTexture::Alignment::Center;
  // Per-draw filter override (graphics::TEXTURE_FILTER_*); nullopt = the
  // texture's own filter, which is also how batching stays unchanged.
  std::optional<int> filter;

  HasImage(
      afterhours::texture_manager::Texture tex,
      std::optional<afterhours::texture_manager::Rectangle> src = std::nullopt,
      afterhours::texture_manager::HasTexture::Alignment align =
          afterhours::texture_manager::HasTexture::Alignment::Center)
      : texture(tex), source_rect(src), alignment(align) {}
};

struct HasImageTint : BaseComponent {
  Color color;
  explicit HasImageTint(Color value) : color(value) {}
};

struct HasOpacity : BaseComponent {
  float value = 1.0f;
  HasOpacity() = default;
  explicit HasOpacity(float v) : value(v) {}
};

struct HasButtonAnimState : BaseComponent {
  bool hovered = false;
};

struct HasBlur : BaseComponent {
  float radius = 0.f;
};

struct HasShader : BaseComponent {
  graphics::ShaderType *shader = nullptr;
};

struct HasBlend : BaseComponent {
  blend::Mode mode = blend::Mode::Alpha;
};

struct BlurRequest {
  RectangleType rect;
  float radius;
};
inline std::vector<BlurRequest> &blur_requests() {
  static std::vector<BlurRequest> requests;
  return requests;
}

struct HasUIModifiers : BaseComponent {
  float scale = 1.0f;
  float translate_x = 0.f;
  float translate_y = 0.f;
  float rotation = 0.f; // Rotation in degrees
  float origin_x = 0.5f;
  float origin_y = 0.5f;

  Vector2Type rotation_center(RectangleType rect) const {
    return {rect.x + rect.width * origin_x, rect.y + rect.height * origin_y};
  }

  bool contains_rotated(RectangleType rect, float px, float py) const {
    if (rotation == 0.f)
      return px >= rect.x && px <= rect.x + rect.width && py >= rect.y &&
             py <= rect.y + rect.height;
    const Vector2Type pivot = rotation_center(rect);
    const float rad = -rotation * 3.14159265358979323846f / 180.f;
    const float c = std::cos(rad), s = std::sin(rad);
    const float dx = px - pivot.x, dy = py - pivot.y;
    const float lx = pivot.x + dx * c - dy * s;
    const float ly = pivot.y + dx * s + dy * c;
    return lx >= rect.x && lx <= rect.x + rect.width && ly >= rect.y &&
           ly <= rect.y + rect.height;
  }
  RectangleType apply_modifier(RectangleType rect) const {
    // Apply scale first
    float s = scale;
    if (s != 1.0f) {
      float px = rect.x + rect.width * origin_x;
      float py = rect.y + rect.height * origin_y;
      float new_w = rect.width * s;
      float new_h = rect.height * s;
      rect.x = px - new_w * origin_x;
      rect.y = py - new_h * origin_y;
      rect.width = new_w;
      rect.height = new_h;
    }
    // Apply translate (only once!)
    if (translate_x != 0.f || translate_y != 0.f) {
      rect.x += translate_x;
      rect.y += translate_y;
    }
    return rect;
  }
};

struct HasHitExpand : BaseComponent {
  float pad_x = 0.f;
  float pad_y = 0.f;
};

// Shadow styles for UI elements
enum struct ShadowStyle {
  Hard, // Sharp offset shadow (retro/flat design)
  Soft  // Blurred/layered shadow (modern/soft design)
};

// Shadow configuration (plain struct like Margin/Padding)
struct Shadow {
  ShadowStyle style = ShadowStyle::Soft;
  float offset_x = 4.0f;
  float offset_y = 4.0f;
  float blur_radius = 8.0f;
  Color color = Color{0, 0, 0, 80};

  static Shadow hard(float ox = 4.0f, float oy = 4.0f,
                     Color c = Color{0, 0, 0, 120}) {
    return Shadow{ShadowStyle::Hard, ox, oy, 0.0f, c};
  }

  static Shadow soft(float ox = 4.0f, float oy = 6.0f, float blur = 12.0f,
                     Color c = Color{0, 0, 0, 60}) {
    return Shadow{ShadowStyle::Soft, ox, oy, blur, c};
  }
};

// Component for entities that have shadows
struct HasShadow : BaseComponent {
  Shadow shadow;
  HasShadow() = default;
  explicit HasShadow(const Shadow &s) : shadow(s) {}
};

struct Glow {
  float radius = 12.f;
  Color color = Color{255, 255, 255, 80};
};

struct HasGlow : BaseComponent {
  Glow glow;
  HasGlow() = default;
  explicit HasGlow(const Glow &g) : glow(g) {}
};

// Border line style
enum struct BorderStyle { Solid, Dotted };

// Per-side border configuration
struct BorderSide {
  Color color = Color{0, 0, 0, 0};
  Size thickness = pixels(0.0f);
  BorderStyle style = BorderStyle::Solid;
  bool has_border() const { return thickness.value > 0.0f && color.a > 0; }
};

// Border configuration for UI elements
// Supports uniform or per-side borders.
struct Border {
  BorderSide top, right, bottom, left;

  // Uniform border factory (backwards compatible)
  static Border all(Color color, Size thickness,
                    BorderStyle style = BorderStyle::Solid) {
    BorderSide s{color, thickness, style};
    return {s, s, s, s};
  }

  bool has_border() const {
    return top.has_border() || right.has_border() || bottom.has_border() ||
           left.has_border();
  }

  bool is_uniform() const {
    auto colors_equal = [](const Color &a, const Color &b) {
      return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
    };
    return colors_equal(top.color, right.color) &&
           colors_equal(right.color, bottom.color) &&
           colors_equal(bottom.color, left.color) &&
           top.thickness.value == right.thickness.value &&
           right.thickness.value == bottom.thickness.value &&
           bottom.thickness.value == left.thickness.value;
  }

  // Convenience accessors for uniform border (returns top side values)
  Color uniform_color() const { return top.color; }
  Size uniform_thickness() const { return top.thickness; }

  // Legacy accessors for code that assumes uniform borders
  Color color_compat() const { return top.color; }
  Size thickness_compat() const { return top.thickness; }
};

// Component for entities that have borders
struct HasBorder : BaseComponent {
  Border border;
  HasBorder() = default;
  explicit HasBorder(const Border &b) : border(b) {}
};

// Cursor types for hover behavior
enum struct CursorType { Default, Pointer, Text, ResizeH, ResizeV };

// Component for entities that change cursor on hover
struct HasCursor : BaseComponent {
  CursorType cursor = CursorType::Default;
  explicit HasCursor(CursorType c = CursorType::Default) : cursor(c) {}
};

// Bevel styles for classic raised/sunken borders
enum class BevelStyle { None, Raised, Sunken };

// Bevel border configuration
struct BevelBorder {
  Color light_color = Color{255, 255, 255, 255};
  Color dark_color = Color{128, 128, 128, 255};
  float thickness = 1.0f;
  BevelStyle style = BevelStyle::Raised;

  bool has_bevel() const {
    return thickness > 0.0f && style != BevelStyle::None;
  }
};

// Component for entities that have bevel borders
struct HasBevelBorder : BaseComponent {
  BevelBorder bevel;
  HasBevelBorder() = default;
  explicit HasBevelBorder(const BevelBorder &b) : bevel(b) {}
};

// Nine-slice border configuration
// Renders a texture as a 9-slice border that scales properly
struct NineSliceBorder {
  texture_manager::Texture texture;
  int left = 16;   // Source texture slice width (left edge)
  int top = 16;    // Source texture slice height (top edge)
  int right = 16;  // Source texture slice width (right edge)
  int bottom = 16; // Source texture slice height (bottom edge)
  Color tint = Color{255, 255, 255, 255};

  // Convenience constructor with uniform slice size
  static NineSliceBorder uniform(texture_manager::Texture tex, int slice_size,
                                 Color tint_color = Color{255, 255, 255, 255}) {
    return NineSliceBorder{tex,        slice_size, slice_size,
                           slice_size, slice_size, tint_color};
  }

  // Convenience constructor with custom slice sizes
  static NineSliceBorder custom(texture_manager::Texture tex, int left_,
                                int top_, int right_, int bottom_,
                                Color tint_color = Color{255, 255, 255, 255}) {
    return NineSliceBorder{tex, left_, top_, right_, bottom_, tint_color};
  }
};

// Component for entities that have 9-slice borders
struct HasNineSliceBorder : BaseComponent {
  NineSliceBorder nine_slice;
  HasNineSliceBorder() = default;
  explicit HasNineSliceBorder(const NineSliceBorder &n) : nine_slice(n) {}
};

// Circular progress indicator state
// Stores value (0-1) and visual configuration
struct HasCircularProgressState : BaseComponent {
  float value = 0.0f;                            // Progress value 0.0 to 1.0
  float thickness = 8.0f;                        // Ring thickness in pixels
  Degrees start_angle = Degrees::top();          // Start angle (top = -90°)
  Color track_color = Color{128, 128, 128, 100}; // Background track color
  Color fill_color = Color{100, 200, 100, 255};  // Progress fill color

  HasCircularProgressState() = default;
  explicit HasCircularProgressState(float val, float thick = 8.0f)
      : value(val), thickness(thick) {}

  HasCircularProgressState &set_value(float v) {
    value = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
    return *this;
  }
  HasCircularProgressState &set_thickness(float t) {
    thickness = t;
    return *this;
  }
  HasCircularProgressState &set_start_angle(Degrees angle) {
    start_angle = angle;
    return *this;
  }
  HasCircularProgressState &set_track_color(Color c) {
    track_color = c;
    return *this;
  }
  HasCircularProgressState &set_fill_color(Color c) {
    fill_color = c;
    return *this;
  }
};

// Overflow behavior for a UI box on a given axis.
//   Visible — children can overflow; no clipping (default).
//   Hidden  — children are clipped to the box bounds.
//   Scroll  — children are clipped and the user can scroll.
//   Auto    — like Scroll, but only clips/scrolls when content exceeds
//   viewport.
//             When content fits, behaves like Visible (no clipping, no scroll).
enum class Overflow { Visible, Hidden, Scroll, Auto };

// A decoration in a scrollbar's track: a search hit, an error, a bookmark.
// Offset and extent are content pixels on `axis`, because the caller knows
// where its lines are and shouldn't have to know how tall the track ended
// up. Colour is the caller's, alpha included -- marks paint last, so a
// translucent colour is how you keep the thumb readable under them.
struct ScrollMark {
  float offset = 0.f;
  float extent = 0.f; // 0: the two-pixel floor
  ColorType color{};
  Axis axis = Axis::Y;
};

// When a scroll view's bar is on screen.
//   Always      — whenever the content overflows. The long-standing
//                 behaviour, and still the default.
//   Never       — the view supplies its own, or one would be noise.
//   WhileActive — macOS overlay scrollers. Nothing at rest, a bar while the
//                 view is being scrolled or the pointer is over it, then gone
//                 again after the theme's hold and fade.
//
// A bool couldn't say the third one, so apps drove the bool from their own
// hover test every frame. That gets the resting state right and the activity
// half wrong: a flick whose momentum carries on after the pointer leaves
// scrolls a list with no bar on it, and a keyboard Page Down never shows one.
enum class ScrollbarVisibility { Always, Never, WhileActive };

// How long ago a view was last scrolled, and therefore whether its bar shows.
//
// `seconds_since_activity` counts up by the frame's dt rather than reading a
// clock, for two reasons. A test can advance it exactly, which a wall clock
// doesn't allow, and a paused or hitched app doesn't come back to find every
// bar already gone. It starts past any hold a theme would ask for, so a view
// nobody has touched is at rest rather than briefly active on its first
// frame.
struct ScrollActivity {
  static constexpr float kNever = 1.0e6f;
  float seconds_since_activity = kNever;
  // The pointer is over the view this frame. Written by the scroll input
  // system, which is the one place that already knows, and read by the
  // renderer in the same frame.
  bool pointer_over = false;

  void note_activity() { seconds_since_activity = 0.f; }
  [[nodiscard]] bool ever_active() const {
    return seconds_since_activity < kNever;
  }
};

// Scroll view state - enables scrolling content within a clipped viewport
struct HasScrollView : BaseComponent {
  Vector2Type scroll_offset = {0, 0}; // Current (rendered) scroll position
  Vector2Type scroll_target = {0, 0}; // Desired scroll position (wheel writes
                                      // here; scroll_offset eases toward it for
                                      // smooth, momentum-like scrolling)
  Vector2Type content_size = {0, 0};  // Total size of all children (computed)
  // Pixels of rows a virtualized list chose not to build, added into
  // content_size so the scrollbar still spans the whole list.
  Vector2Type unbuilt_content_size = {0, 0};
  size_t virtual_first = 0, virtual_last = 0;
  size_t virtual_visible_first = 0, virtual_visible_last = 0;
  size_t virtual_count = 0;

  // Hold the viewport on whatever child is at the top of it when content is
  // added or removed above, the way a browser does. Off by default: it costs a
  // scan of the children, and a view that only ever grows at the bottom does
  // not need it.
  bool anchor_scroll = false;
  // The child the viewport is pinned to, and where it sat inside the content
  // last frame. Comparing that position against this frame's is how a change
  // above the fold is detected without anyone reporting one.
  EntityID anchor_child = -1;
  float anchor_child_y = 0.f;
  size_t anchor_item_key = 0;
  bool has_anchor_item_key = false;
  // Unset until a layout pass has measured it. A plain {0,0} could not be told
  // apart from a view genuinely measured as empty, so a consumer windowing its
  // content read zero on frame one and quietly built everything.
  std::optional<Vector2Type> viewport_size;
  float scroll_speed = 20.0f;         // Pixels per scroll wheel notch
  float scroll_speed_precise = 20.0f;
  // Fraction of the remaining distance covered per 60fps frame. 1.0 (default)
  // snaps, matching the behaviour before smoothing existed; ~0.25 glides.
  float scroll_smoothing = 1.0f;
  // What ease_scroll last wrote, so a caller assigning scroll_offset directly
  // can be told apart from the easing's own output.
  Vector2Type last_eased_offset = {0, 0};
  bool vertical_enabled = true;       // Allow vertical scrolling
  bool horizontal_enabled = false;    // Allow horizontal scrolling
  bool invert_scroll = false;         // Invert scroll direction (non-natural)
  bool config_owned = false;
  bool auto_overflow =
      false; // Auto mode: only clip/scroll when content overflows
  // Non-zero: views sharing an id scroll together, on enabled axes only.
  size_t sync_group = 0;
  Vector2Type last_synced = {0, 0}; // what the sync last wrote

  HasScrollView() = default;
  explicit HasScrollView(float speed) : scroll_speed(speed) {}
  HasScrollView(bool vert, bool horiz)
      : vertical_enabled(vert), horizontal_enabled(horiz) {}

  // Measured size, or zero while unmeasured. Callers that must tell the two
  // apart should read viewport_size directly.
  Vector2Type viewport_or_zero() const {
    return viewport_size.value_or(Vector2Type{0, 0});
  }

  // Jump to an end in one call. Offset, target and last_eased move together:
  // writing only the offset reads as a caller edit the next ease undoes by
  // gliding back toward the stale target (hanabi #476).
  //
  // Each of these notes its own activity, and it has to: moving last_eased
  // along is precisely what stops ease_scroll from noticing, so a jump that
  // didn't say so would be the one kind of scrolling a WhileActive bar
  // never reported. A jump to where the view already is says nothing, which
  // keeps a screen that calls scroll_to_top on entry from flashing a bar.
  void scroll_to_top() { jump_to({scroll_offset.x, 0.f}); }
  void scroll_to_bottom() { jump_to({scroll_offset.x, bottom_offset()}); }
  void scroll_to_left() { jump_to({0.f, scroll_offset.y}); }
  void scroll_to_right() { jump_to({right_offset(), scroll_offset.y}); }

  // Jump to a content offset in one call, on both axes at once. Clamped to
  // the measured extents; an unmeasured view takes the raw value and clamps
  // on its first measure (same sentinel rule as the ends).
  void scroll_to(Vector2Type offset) { jump_to(offset); }

private:
  void jump_to(Vector2Type offset) {
    const Vector2Type before = scroll_offset;
    scroll_offset = scroll_target = last_eased_offset = offset;
    clamp_scroll();
    if (scroll_offset.x != before.x || scroll_offset.y != before.y)
      note_scroll_activity();
  }

public:
  // Furthest valid offset per axis. Unmeasured: a sentinel the first clamp
  // brings to the real max.
  [[nodiscard]] float bottom_offset() const {
    return viewport_size.has_value()
               ? std::max(0.f, content_size.y - viewport_size->y)
               : 1e9f;
  }
  [[nodiscard]] float right_offset() const {
    return viewport_size.has_value()
               ? std::max(0.f, content_size.x - viewport_size->x)
               : 1e9f;
  }

  // Clamp scroll offset AND target to valid bounds (0 to max scrollable).
  void clamp_scroll() {
    // An unmeasured view has no bounds to clamp against; clamping to a zero
    // viewport would pin the offset to the top before the first layout.
    if (!viewport_size.has_value())
      return;
    float max_scroll_y = std::max(0.0f, content_size.y - viewport_size->y);
    scroll_offset.y = std::clamp(scroll_offset.y, 0.0f, max_scroll_y);
    scroll_target.y = std::clamp(scroll_target.y, 0.0f, max_scroll_y);
    // Horizontal scrolling (not enabled in MVP but structure is here)
    float max_scroll_x = std::max(0.0f, content_size.x - viewport_size->x);
    scroll_offset.x = std::clamp(scroll_offset.x, 0.0f, max_scroll_x);
    scroll_target.x = std::clamp(scroll_target.x, 0.0f, max_scroll_x);
    // Clamping is our own edit, not a caller's, so do not let the next ease
    // mistake it for one and drag the target back out of bounds.
    last_eased_offset = scroll_offset;
  }

  // Ease the rendered offset toward the target, once per frame.
  //
  // This is also where a view learns it was scrolled, because it's the one
  // place every kind of scrolling passes through. The wheel writes the
  // target, a thumb drag and scroll_to write both, and a caller that does
  // `scroll_offset.y = top` -- which is how the command picker and the
  // terminal still reveal a row -- writes neither of the fields a system
  // owns. Noting activity at each of those sites would miss the last group
  // entirely and need a new line every time someone adds another. Movement
  // is the honest signal, and it covers all of them.
  //
  // Two things deliberately aren't activity. Clamping moves the offset when
  // the content shrinks under a view nobody touched, and it resyncs
  // last_eased_offset, so it doesn't read as a caller edit here. Anchoring
  // does the same when rows arrive above the fold: the reader's place hasn't
  // changed, so a bar appearing to announce it would be noise. And a wheel
  // notch at the end of a list moves nothing, because the clamp ate it --
  // the view really didn't scroll.
  void ease_scroll(float dt) {
    activity.seconds_since_activity += std::max(dt, 0.f);
    // A caller that assigns scroll_offset directly (scroll-to-top, scrollbar
    // drag) is authoritative: bring the target along instead of reverting it.
    if (scroll_offset.x != last_eased_offset.x ||
        scroll_offset.y != last_eased_offset.y) {
      scroll_target = scroll_offset;
      activity.note_activity();
    }

    if (motion::is_instant() || scroll_smoothing >= 1.0f ||
        scroll_smoothing <= 0.0f) {
      if (scroll_offset.x != scroll_target.x ||
          scroll_offset.y != scroll_target.y)
        activity.note_activity();
      scroll_offset = scroll_target;
      last_eased_offset = scroll_offset;
      return;
    }

    // Convert the per-60fps-frame fraction to elapsed time, so the glide takes
    // the same wall-clock time on a 120Hz display as on a 60Hz one.
    const float alpha =
        1.0f - std::pow(1.0f - scroll_smoothing, std::max(dt, 0.0f) * 60.0f);
    auto step = [alpha](float cur, float tgt) {
      const float d = tgt - cur;
      if (d > -0.5f && d < 0.5f)
        return tgt; // settle exactly, no perpetual sub-pixel redraw
      return cur + d * alpha;
    };
    const Vector2Type before = scroll_offset;
    scroll_offset.y = step(scroll_offset.y, scroll_target.y);
    scroll_offset.x = step(scroll_offset.x, scroll_target.x);
    // Momentum counts for as long as it lasts. Without this a flick would
    // start fading while the list was still moving under it, which is the
    // exact case the hover workaround got wrong.
    if (scroll_offset.x != before.x || scroll_offset.y != before.y)
      activity.note_activity();
    last_eased_offset = scroll_offset;
  }

  // Say the view was scrolled by something that didn't move it yet, or that
  // this frame's ease won't see. The scroll systems use it for a held thumb
  // and for a wheel notch, both of which should show the bar on the frame
  // they happen rather than the one after; a caller with its own keyboard
  // paging can use it too.
  void note_scroll_activity() { activity.note_activity(); }

  // Check if content exceeds viewport (scrolling needed)
  bool needs_scroll_y() const { return content_size.y > viewport_or_zero().y; }
  bool needs_scroll_x() const { return content_size.x > viewport_or_zero().x; }

  // Whether this view has a bar at all, and when it shows.
  //
  // `show_scrollbar` keeps its old meaning exactly, and it's checked first,
  // so a view that switches the bar off doesn't need to know the enum exists
  // and one that set the bool from a hover test keeps working. The enum only
  // decides timing for a view whose bar is on. Read the answer through
  // scrollbar_visibility() rather than either field, or the two spellings
  // will eventually disagree somewhere.
  bool show_scrollbar = true;
  ScrollbarVisibility scrollbar_timing = ScrollbarVisibility::Always;
  ScrollActivity activity;
  bool scrollbar_gutter = false;

  [[nodiscard]] ScrollbarVisibility scrollbar_visibility() const {
    return show_scrollbar ? scrollbar_timing : ScrollbarVisibility::Never;
  }
  void set_scrollbar_visibility(ScrollbarVisibility visibility) {
    show_scrollbar = visibility != ScrollbarVisibility::Never;
    scrollbar_timing = visibility == ScrollbarVisibility::Never
                           ? ScrollbarVisibility::Always
                           : visibility;
  }
  // Set while the thumb is held. The drag owns scroll_offset until released.
  bool dragging_scrollbar = false;
  bool drag_is_vertical = true;
  float drag_grab_offset = 0.f; // cursor's distance from the thumb's near edge
  // Sizes, not raw px: a 6px bar authored at 720p is half as thick, relative
  // to everything around it, on a 1440p window. h720 scales with the screen.
  Size scrollbar_thickness = h720(6.f);
  Size scrollbar_min_thumb = h720(24.f); // grabbable even on a 10k-row list
  // Usages by default so a bar follows a theme swap; explicit colours win.
  Theme::Usage scrollbar_track_usage = Theme::Usage::Background;
  Theme::Usage scrollbar_thumb_usage = Theme::Usage::FontMuted;
  std::optional<ColorType> scrollbar_track_color;
  std::optional<ColorType> scrollbar_thumb_color;
  // Where the track sits in the view, and how far the thumb stands inside
  // the track. Axis-agnostic: begin/end run along the bar (past a header, or
  // short of a footer), edge is in from the view's own edge, and the thumb
  // inset is across the bar, which is what makes a wide slot with a narrow
  // thumb in it.
  Size scrollbar_track_inset_begin = pixels(0.f);
  Size scrollbar_track_inset_end = pixels(0.f);
  Size scrollbar_track_inset_edge = pixels(0.f);
  Size scrollbar_thumb_inset = pixels(0.f);
  // Classic chrome, opt-in field by field. The bevel dresses the parts you
  // grab (thumb and arrow buttons); the track gets its own because a sunken
  // slot under a raised thumb is the whole point, and one field could not
  // say both. Unset keeps the flat capsule.
  std::optional<BevelBorder> scrollbar_bevel;
  std::optional<BevelBorder> scrollbar_track_bevel;
  bool scrollbar_arrow_buttons = false;
  // One arrow press in content pixels. Unset means scroll_speed, so an
  // arrow and a wheel notch move the same distance unless told otherwise.
  std::optional<Size> scrollbar_arrow_step;
  std::optional<ColorType> scrollbar_arrow_color;
  // Which button is held (-1 begin, +1 end, 0 neither), on which axis, and
  // for how long. The render reads it to sink the button; the drag system
  // owns it. Seconds accumulate from dt, never a clock, so a test can hold
  // a button for exactly long enough.
  int scrollbar_arrow_held = 0;
  bool scrollbar_arrow_vertical = true;
  float scrollbar_arrow_hold_seconds = 0.f;
  float scrollbar_arrow_repeat_seconds = 0.f;
  // Replaced wholesale when a config states marks; a rebuild with no
  // opinion leaves them, like the scrollbar style.
  std::vector<ScrollMark> scroll_marks;
};

// A scrollbar a preset can state, instead of a panel built first and poked
// afterwards. Sizes rather than pixels, like the fields they land on, so a
// bar authored at 720p keeps its weight on a 1440p window. Visibility timing
// is not here: that is gap #94's ScrollbarVisibility, and two enums meaning
// "show the bar" would be worse than the bool.
struct ScrollbarStyle {
  Size thickness = h720(6.f);
  Size min_thumb = h720(24.f);
  std::optional<ColorType> track_color;
  std::optional<ColorType> thumb_color;
  Size track_inset_begin = pixels(0.f);
  Size track_inset_end = pixels(0.f);
  Size track_inset_edge = pixels(0.f);
  Size thumb_inset = pixels(0.f);
  bool show = true;
  std::optional<BevelBorder> bevel;
  std::optional<BevelBorder> track_bevel;
  bool arrow_buttons = false;
  std::optional<Size> arrow_step;
  std::optional<ColorType> arrow_color;

  void apply_to(HasScrollView &scroll) const {
    scroll.scrollbar_thickness = thickness;
    scroll.scrollbar_min_thumb = min_thumb;
    scroll.scrollbar_track_color = track_color;
    scroll.scrollbar_thumb_color = thumb_color;
    scroll.scrollbar_track_inset_begin = track_inset_begin;
    scroll.scrollbar_track_inset_end = track_inset_end;
    scroll.scrollbar_track_inset_edge = track_inset_edge;
    scroll.scrollbar_thumb_inset = thumb_inset;
    scroll.show_scrollbar = show;
    scroll.scrollbar_bevel = bevel;
    scroll.scrollbar_track_bevel = track_bevel;
    scroll.scrollbar_arrow_buttons = arrow_buttons;
    scroll.scrollbar_arrow_step = arrow_step;
    scroll.scrollbar_arrow_color = arrow_color;
  }
};

// Retained row geometry for a measured virtual_list (hanabi #420). The
// prefix is summed once and kept on the list entity; height_of is re-asked
// only for the dirty range, because asking is the expensive part (it wraps
// text). Rows are in the caller's unscaled units.
struct HasVirtualListIndex : BaseComponent {
  std::vector<float> heights;
  // double: a float32 prefix sum drifts by hundreds of px at 100k rows
  std::vector<double> prefix; // prefix[i] = height of rows [0, i)
  float uniform_height = 0.f;
  size_t row_count = 0;
  // The pending re-measure range [dirty_from, dirty_to). Its empty value is
  // the union identity [kDirtyEmpty, 0), so invalidate is an unconditional
  // min/max with no empty case to branch on.
  static constexpr size_t kDirtyEmpty = static_cast<size_t>(-1);
  size_t dirty_from = kDirtyEmpty;
  size_t dirty_to = 0;
  size_t prefix_from = 0; // prefix entries before this are current
  size_t pending_prepend = 0;
  float last_scale = 1.f;
  float last_gap = 0.f;
  std::unordered_map<size_t, EntityID> key_slots;
  EntityID next_key_slot = 0;

  void invalidate(size_t first, size_t last) {
    dirty_from = std::min(dirty_from, first);
    dirty_to = std::max(dirty_to, last);
    prefix_from = std::min(prefix_from, first);
  }
};

// How strongly a view's bar paints this frame, from 0 to 1. Pure, like the
// geometry below, so both renderers read one answer and a test can walk the
// whole timeline without a window.
//
// Appearing is immediate and leaving is gradual, which is the asymmetry that
// makes overlay scrollers feel right: a bar that faded in would lag the
// scroll it's reporting, and one that vanished the instant you stopped would
// blink between wheel notches. Instant motion keeps the hold and drops the
// fade. The hold isn't motion -- it's how long the indicator stays useful,
// and someone who asked for less animation still needs time to read where
// they landed -- while the fade is exactly the part they asked to be rid of.
// That's the same reading Reveal and the toast use: snap to the final state,
// don't skip the state.
inline float scrollbar_alpha(const HasScrollView &scroll, const Theme &theme) {
  switch (scroll.scrollbar_visibility()) {
  case ScrollbarVisibility::Never:
    return 0.f;
  case ScrollbarVisibility::Always:
    return 1.f;
  case ScrollbarVisibility::WhileActive:
    break;
  }
  // Held, or pointed at: full strength, and no clock to consult. Hover is
  // part of the bargain rather than a bonus, because a bar you can't see
  // until you've already scrolled can't be grabbed, and the reference
  // behaviour shows it while the pointer is over the list.
  if (scroll.dragging_scrollbar || scroll.scrollbar_arrow_held != 0 ||
      scroll.activity.pointer_over)
    return 1.f;
  const float since = scroll.activity.seconds_since_activity;
  const float hold = std::max(0.f, theme.scrollbar_hold_seconds);
  if (!(since >= 0.f))
    return 0.f; // NaN from a caller's dt shouldn't pin a bar on screen
  if (since < hold)
    return 1.f;
  const float fade = motion::is_instant()
                         ? 0.f
                         : std::max(0.f, theme.scrollbar_fade_seconds);
  if (fade <= 0.f)
    return 0.f;
  return std::clamp(1.f - (since - hold) / fade, 0.f, 1.f);
}

// Where a scroll view's bar goes; empty when it needs none. Pure, so it is
// testable without a renderer and both render paths read the same answer.
struct ScrollbarGeometry {
  bool visible = false;
  RectangleType track{};
  RectangleType thumb{};
  // Square buttons at the ends of the full bar, empty when they were not
  // asked for or the bar is too short to hold both and a track worth
  // dragging. The track above is already shortened by them, so every
  // consumer of the track -- drag, marks, paint -- agrees for free.
  RectangleType begin_button{};
  RectangleType end_button{};
  [[nodiscard]] bool has_arrow_buttons() const {
    return begin_button.width > 0.f && begin_button.height > 0.f;
  }
};

/// A bar's sizes, resolved to pixels. Both the draw and the drag need these,
/// and a scrollbar you cannot grab where you can see it is exactly what two
/// copies of this arithmetic would produce.
struct ScrollbarMetrics {
  float thickness = 0.f;
  float min_thumb = 0.f;
  float track_inset_begin = 0.f;
  float track_inset_end = 0.f;
  float track_inset_edge = 0.f;
  float thumb_inset = 0.f;
  bool arrow_buttons = false;
  float arrow_step = 0.f; // 0: the drag system falls back to scroll_speed
};
inline ScrollbarMetrics scrollbar_metrics(const HasScrollView &scroll,
                                          ScalingMode mode, float screen_h,
                                          float ui_scale = 1.f) {
  const auto px = [&](const Size &size) {
    return resolve_to_pixels(size, screen_h, mode, ui_scale);
  };
  return {px(scroll.scrollbar_thickness), px(scroll.scrollbar_min_thumb),
          px(scroll.scrollbar_track_inset_begin),
          px(scroll.scrollbar_track_inset_end),
          px(scroll.scrollbar_track_inset_edge),
          px(scroll.scrollbar_thumb_inset), scroll.scrollbar_arrow_buttons,
          scroll.scrollbar_arrow_step ? px(*scroll.scrollbar_arrow_step) : 0.f};
}

/// `view` is the scroll view's on-screen rect, `vertical` picks the axis, and
/// the sizes arrive already resolved to pixels -- the caller has the screen
/// dimensions, and keeping them out of here keeps this a pure function.
inline ScrollbarGeometry scrollbar_geometry(const HasScrollView &scroll,
                                            const RectangleType &view,
                                            bool vertical,
                                            const ScrollbarMetrics &m) {
  ScrollbarGeometry g;
  const bool needed = vertical ? scroll.needs_scroll_y() : scroll.needs_scroll_x();
  // Timing isn't geometry. A WhileActive bar at rest still has a track and a
  // thumb, because the drag has to know where they'd be the moment the
  // pointer arrives, and because the gutter reserved that space either way.
  // scrollbar_alpha decides whether anyone paints it.
  if (scroll.scrollbar_visibility() == ScrollbarVisibility::Never || !needed)
    return g;

  const float thickness = std::max(1.f, m.thickness);
  const float extent = vertical ? view.height : view.width;
  const float content = vertical ? scroll.content_size.y : scroll.content_size.x;
  const float offset = vertical ? scroll.scroll_offset.y : scroll.scroll_offset.x;
  if (extent <= 0.f || content <= 0.f)
    return g;
  const float begin = std::max(0.f, m.track_inset_begin);
  const float end = std::max(0.f, m.track_inset_end);
  const float edge = std::max(0.f, m.track_inset_edge);
  float track_len = extent - begin - end;
  if (track_len <= 0.f)
    return g; // insets that leave no track leave no bar
  // Arrow buttons are square, so their length along the bar is its
  // thickness. A bar too short for both buttons and a usable track drops
  // the buttons rather than shrinking them into targets nobody can hit.
  const float arrow_len =
      m.arrow_buttons && track_len >= thickness * 2.f + 8.f ? thickness : 0.f;
  track_len -= arrow_len * 2.f;
  const float track_begin = begin + arrow_len;

  // The thumb is the visible fraction OF THE TRACK, floored to stay
  // grabbable, which is why travel below is (track_len - len) and not the
  // plain ratio -- the ratio parks it short of the end on long content, and
  // a shortened track would park it shorter still.
  const float len = std::min(
      track_len, std::max(m.min_thumb, track_len * (extent / content)));
  const float max_scroll = std::max(0.f, content - extent);
  const float progress = max_scroll > 0.f ? std::clamp(offset / max_scroll, 0.f, 1.f) : 0.f;
  const float travel = std::max(0.f, track_len - len);
  const float thumb_inset =
      std::clamp(m.thumb_inset, 0.f, std::max(0.f, thickness * 0.5f - 0.5f));
  const float thumb_thickness = thickness - thumb_inset * 2.f;

  g.visible = true;
  if (vertical) {
    g.track = {view.x + view.width - edge - thickness, view.y + track_begin,
               thickness, track_len};
    g.thumb = {g.track.x + thumb_inset, g.track.y + progress * travel,
               thumb_thickness, len};
  } else {
    g.track = {view.x + track_begin, view.y + view.height - edge - thickness,
               track_len, thickness};
    g.thumb = {g.track.x + progress * travel, g.track.y + thumb_inset, len,
               thumb_thickness};
  }
  if (arrow_len > 0.f && vertical) {
    g.begin_button = {g.track.x, view.y + begin, thickness, arrow_len};
    g.end_button = {g.track.x, g.track.y + g.track.height, thickness,
                    arrow_len};
  } else if (arrow_len > 0.f) {
    g.begin_button = {view.x + begin, g.track.y, arrow_len, thickness};
    g.end_button = {g.track.x + g.track.width, g.track.y, arrow_len,
                    thickness};
  }
  return g;
}

// Thickness and minimum thumb alone, for a caller that has only those two
// resolved. The insets need a screen height to resolve, so they are zero
// here rather than guessed; scrollbar_metrics is the door that carries them.
inline ScrollbarGeometry scrollbar_geometry(const HasScrollView &scroll,
                                            const RectangleType &view,
                                            bool vertical, float thickness_px,
                                            float min_thumb_px) {
  return scrollbar_geometry(
      scroll, view, vertical,
      ScrollbarMetrics{.thickness = thickness_px, .min_thumb = min_thumb_px});
}

// Where one mark goes in a track, or nothing when it doesn't belong there.
// Proportional to the content, not to thumb travel: the track is a map of
// the document, and a minimum-size thumb must not bend that map. Pure for
// the same reason scrollbar_geometry is.
inline std::optional<RectangleType>
scroll_mark_rect(const ScrollMark &mark, const HasScrollView &scroll,
                 bool vertical, const ScrollbarGeometry &geometry) {
  if (!geometry.visible || !std::isfinite(mark.offset) ||
      !std::isfinite(mark.extent) ||
      mark.axis != (vertical ? Axis::Y : Axis::X))
    return std::nullopt;
  const float content = vertical ? scroll.content_size.y : scroll.content_size.x;
  const float track_len = vertical ? geometry.track.height : geometry.track.width;
  if (content <= 0.f || track_len <= 0.f)
    return std::nullopt;
  const float extent = std::max(mark.extent, 0.f);
  if (mark.offset + extent < 0.f || mark.offset > content)
    return std::nullopt; // entirely past an end, not clamped into a lie
  const float scale = track_len / content;
  float len = std::clamp(extent * scale, 2.f, track_len);
  float along = std::clamp(mark.offset * scale, 0.f, track_len - len);
  if (vertical)
    return RectangleType{geometry.track.x, geometry.track.y + along,
                         geometry.track.width, len};
  return RectangleType{geometry.track.x + along, geometry.track.y, len,
                       geometry.track.height};
}

// Marker component that enables scissor clipping for children
// Unlike HasScrollView, this only clips without scroll functionality
struct HasClipChildren : BaseComponent {};

// Tag IDs for UI overlay input exclusivity.
enum class UITag : TagId {
  DrawOnly = 41,
  InputExclusivity =
      40, // Entity's tree receives exclusive input, blocking all
          // other entities. Used by overlay components (dropdowns,
          // popovers, etc.) that should consume clicks without
          // passing them through to elements behind.
};

// Tag IDs for drag-and-drop entity roles.
// These are set/cleared by the HandleDragGroups systems so that tagged
// entities can be discovered via queries instead of storing EntityIDs.
struct HasDragPreview : BaseComponent {
  EntityID source;
  explicit HasDragPreview(EntityID source_) : source(source_) {}
};

enum class DragTag : TagId {
  // TODO build more confidence around how to set these number to avoid
  // conflicts
  // Right now since UI elements are in their own collection, its not an issue
  // as they wont
  // conflict with Userspace tags, but something to keep in mind
  Group = 50,  // Marker tag attached by drag_group() to its div entity
  Spacer,      // The gap-filling spacer entity
  Overlay,     // The floating visual following the cursor
  DraggedItem, // The child being dragged
  SourceGroup, // The drag_group the item was picked from
  HoverGroup,  // The drag_group currently under the cursor
};

// Singleton component tracking drag-and-drop state across drag_group instances.
// TODO: Consider adding named drag groups and accept-list filtering so the
// engine can prevent drops visually (no spacer in disallowed targets).
// Options:
//   - Event could carry a user-defined type/tag so screens can switch on it
//     instead of comparing EntityIDs.
//   - with_drag_group_id("shop") + with_drag_accept_from({"shop","loot"})
//     would let the pre-layout system skip spacer insertion for disallowed
//     targets, giving proper visual feedback without screen-side workarounds.
struct DragGroupState : BaseComponent {
  struct Event {
    EntityID source_group;
    int source_index;
    EntityID target_group;
    int target_index;
  };

  bool dragging = false;
  int drag_source_index = -1;
  int hover_index = -1;

  static constexpr float edge_scroll_margin_px = 24.f;
  static constexpr float edge_scroll_speed_px_s = 240.f;

  // Pressed but not yet moved past the drag threshold.
  bool armed = false;
  EntityID armed_item = -1;
  EntityID armed_group = -1;

  // Original size of dragged item (for spacer + overlay)
  float dragged_width = 0;
  float dragged_height = 0;

  // Press point relative to the item's top-left; overlay follows it.
  float grab_offset_x = 0;
  float grab_offset_y = 0;

  // Completed events for the screen to consume
  std::vector<Event> events;

  void reset_drag() {
    dragging = false;
    drag_source_index = -1;
    hover_index = -1;
    armed = false;
    armed_item = -1;
    armed_group = -1;
    dragged_width = 0;
    dragged_height = 0;
    grab_offset_x = 0;
    grab_offset_y = 0;
  }
};

} // namespace ui

} // namespace afterhours

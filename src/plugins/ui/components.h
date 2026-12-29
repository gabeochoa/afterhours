#pragma once

#include <any>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>

#include "../animation/instant.h"
#include "../texture_manager.h"
#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../../vendor/magic_enum/magic_enum.hpp"
#endif
#include <algorithm>
#include <bitset>
#include <array>
#include <initializer_list>
#include <span>
#include <functional>
#include <memory>
#include <magic_enum/magic_enum.hpp>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "../../backdrop_blur_types.h"
#include "../../drawing_helpers.h"
#include "../../ecs.h"
#include "../../frame_loop.h"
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

// A div (or anything else) somebody asked ElementResult::clicked() /
// pressed_inside() / pointer_inside_non_consuming() about. Asking is the
// opt-in: the requests below are what ResolveHitTarget reads, and it clears
// them once it has answered, so an element nobody asks about this frame is
// not a hit candidate and cannot block a click meant for a button under it.
// The answers stay put until the next resolution, which is the same timing
// HasClickListener::down gives button() -- a screen reads last frame's
// click while it rebuilds.
struct HasPointerQuery : BaseComponent {
  bool consuming_requested = false;
  bool inspector_requested = false;
  bool clicked = false;
  bool pressed_inside = false;
  bool pointer_inside_non_consuming = false;
  // A release only clicks what the press landed on, even when the press
  // began in empty space near enough that dragging in never tripped the
  // press_moved threshold.
  bool press_began_inside = false;
};

struct HasDragListener : BaseComponent {
  // Held right now, as of the last HandleDrags pass: what an imm widget
  // polls on the next build. The callback also gets the release frame, so
  // a slider applies the final position, but down is already false there.
  bool down = false;
  // This press has moved past threshold_px. Latched for the press, so
  // sweeping back to the start does not turn a drag into a tap again.
  // down is immediate on purpose -- a scrubber has no dead zone and a
  // slider track click sets the value -- and the threshold is what
  // arbitrates a press that started on a child, or answers "is this a
  // drag yet" for a caller that wants the distinction.
  bool dragging = false;
  // Unset is MousePointerState::press_drag_threshold_px. A 583px rail
  // standing for 12,000px of transcript wants a smaller one than a list
  // row does (hanabi #287).
  std::optional<float> threshold_px;
  // Put here by ComponentConfig::with_draggable, so a config that stops
  // asking takes it away again. A listener a widget or the app added by
  // hand is not the config's to remove.
  bool config_owned = false;
  std::function<void(Entity &)> cb;
  HasDragListener(const std::function<void(Entity &)> &callback)
      : cb(callback) {}
};

struct HasLeftRightListener : BaseComponent {
  std::function<void(Entity &, int)> cb;
  HasLeftRightListener(const std::function<void(Entity &, int)> &callback)
      : cb(callback) {}
};

// Focused value adjustment through the host's optional ValueUp/ValueDown
// actions. The callback takes +1 or -1.
struct HasValueListener : BaseComponent {
  std::function<void(Entity &, int)> cb;
  HasValueListener(const std::function<void(Entity &, int)> &callback)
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
  bool full_keyboard = false; // Page/Home/End belong to this slider
  HasSliderState(float val)
      : value(std::isfinite(val) ? std::clamp(val, 0.f, 1.f) : 0.f) {}
};

// TODO: Consider unifying HasStepperState and HasDropdownState — a stepper is
// really just a dropdown variant where only the selected element is shown.
struct HasStepperState : BaseComponent {
  bool changed_since = false;
  // Rewritten every build, because the left/right listener is installed once
  // and has to answer for the ends the caller asked for this frame.
  bool wraps = true;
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

// What tab_container saw last, so a caller can tell which way the selection
// moved without keeping a shadow copy of its own index. `previous_index` is
// empty until the selection first changes, by click or by the caller.
struct HasTabState : BaseComponent {
  size_t active_index = 0;
  std::optional<size_t> previous_index;
  bool primed = false;
};

struct ShouldHide : BaseComponent {};
struct SkipWhenTabbing : BaseComponent {};
struct SelectOnFocus : BaseComponent {};

struct FocusClusterRoot : BaseComponent {};
struct InFocusCluster : BaseComponent {};

// A subtree Tab is confined to (with_focus_scope), and a pane UIContext
// remembers focus for: set_active_focus_scope() in context.h.
struct FocusScope : BaseComponent {};

// A roving focus group: Tab reaches one member, the group's arrows move the
// real focus between members, and Tab leaves. The handle is identity, never
// an index, so a reorder or a recycled slot cannot resurrect the wrong
// control; an ineligible memory simply falls back to the first member.
struct HasFocusGroup : BaseComponent {
  EntityHandle remembered = EntityHandle::invalid();
};

struct FocusProxy : BaseComponent {
  EntityID target = -1;
};

// A face a subtree was explicitly given, for descendants that name none.
// Opt-in rather than "children take their parent's font": most parents
// carry the app default only because defaults filled it in, and inheriting
// that would make a default indistinguishable from a choice. A modal sets
// this when its config names a font, so custom content built after the
// modal call is in the same face as its chrome.
struct HasInheritedFont : BaseComponent {
  std::string font_name;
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
  // Four radii, when one number is not the shape. Wins over both spellings
  // above; the mask still gates, and a zero radius is also sharp.
  std::optional<CornerRadii> corner_radii;
  CornerCurve corner_curve = CornerCurve::Circular;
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
  auto &set_corner_radii(std::optional<CornerRadii> radii) {
    corner_radii = radii;
    return *this;
  }
  auto &set_corner_curve(CornerCurve curve) {
    corner_curve = curve;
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

// The shape a widget paints, or nothing when it named no radii and no curve.
// That nullopt is the legacy invariant, kept in one place: every existing
// widget keeps its exact backend calls, raylib's own rounded rectangle
// included, and only a widget that asked for a shape takes the shared
// outline. Resolved against the rect being painted, so a background inset
// gets the same pixels rather than a rescaled fraction.
inline std::optional<CornerShape>
resolve_corner_shape(const HasRoundedCorners &corners,
                     const RectangleType &rect) {
  if (!corners.corner_radii.has_value() &&
      corners.corner_curve == CornerCurve::Circular)
    return std::nullopt;
  const CornerRadii radii = corners.corner_radii.value_or(CornerRadii::all(
      std::clamp(resolve_roundness(corners.radius_px, corners.roundness, rect),
                 0.f, 1.f) *
      std::min(rect.width, rect.height) * .5f));
  return CornerShape{radii.masked(corners.rounded_corners),
                     corners.corner_curve};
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

// A rectangular mask in the element's own frame, folded into the one
// EntityClip the renderers already open for ancestors. Insets, because
// "how much of each edge is gone" is what a wipe or a reveal is driving;
// bounds() alone is worth asking for, since a shadow, glow or on_draw
// would otherwise paint outside the element while the shader runs. A
// matrix chain carries it as an exact detour shape; a plain rotation
// without one still gets the mask of its unrotated painted rect, and
// corners stay square either way.
struct ShaderClip {
  float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
  bool fractional = false; // insets are shares of width/height, not pixels

  static ShaderClip bounds() { return {}; }
  static ShaderClip inset_px(float l, float t, float r, float b) {
    return {l, t, r, b, false};
  }
  static ShaderClip inset_fraction(float l, float t, float r, float b) {
    return {l, t, r, b, true};
  }
  // The mask in the rect it was given. Insets that meet or cross give an
  // empty rectangle, which draws nothing rather than wrapping round.
  [[nodiscard]] RectangleType resolve(RectangleType rect) const {
    const float l = fractional ? left * rect.width : left;
    const float r = fractional ? right * rect.width : right;
    const float t = fractional ? top * rect.height : top;
    const float b = fractional ? bottom * rect.height : bottom;
    return {rect.x + l, rect.y + t, std::max(0.f, rect.width - l - r),
            std::max(0.f, rect.height - t - b)};
  }
};

// One element's shader, with the values that make it that element's.
//
// with_shader() alone scopes a widget's own draws in a program whose
// uniforms the app set once for the frame, so two widgets sharing a
// program could not differ, and a transition running on one of them had
// nowhere to put its progress. This carries the declared uniform block
// (graphics::ShaderSourceDesc::uniforms, laid out as shader_source.h
// says) and a progress float beside the program; the renderer uploads
// both immediately before that element draws, in both renderers, so the
// next element starting the same program gets its own.
//
// Progress is uploaded after the block, by name, so it wins over whatever
// the block held for that field and the common case -- a static block and
// one moving number -- does not rebuild bytes every frame. It is not
// clamped: a spring overshoots on purpose. A name the program does not
// declare uploads nothing.
struct ElementShader {
  graphics::ShaderType *shader = nullptr;
  std::vector<std::uint8_t> uniforms;
  std::optional<float> progress;
  std::string progress_uniform = "u_progress";
  std::optional<ShaderClip> clip;

  ElementShader() = default;
  explicit ElementShader(graphics::ShaderType &s) : shader(&s) {}

  ElementShader &with_uniforms(std::span<const std::uint8_t> bytes) {
    uniforms.assign(bytes.begin(), bytes.end());
    return *this;
  }
  // The app's own struct, copied. It must match the declared layout,
  // padding included; shader_uniforms() says where the fields landed.
  template <typename T>
    requires std::is_trivially_copyable_v<T>
  ElementShader &with_uniform_block(const T &block) {
    uniforms.resize(sizeof(T));
    std::memcpy(uniforms.data(), &block, sizeof(T));
    return *this;
  }
  ElementShader &with_progress(float value,
                               std::string uniform = "u_progress") {
    progress = value;
    progress_uniform = std::move(uniform);
    return *this;
  }
  ElementShader &with_clip(ShaderClip mask) {
    clip = mask;
    return *this;
  }
  [[nodiscard]] bool uploads_anything() const {
    return !uniforms.empty() || progress.has_value();
  }
  // Block first, progress over it. False when there was nothing to upload
  // or the backend has no shaders; the element still draws.
  bool apply() const {
    if (!shader || shader->id == 0) return false;
    bool any = false;
    if (!uniforms.empty())
      any = apply_shader_uniforms(*shader, uniforms.data(), uniforms.size());
    if (progress)
      any = set_shader_float(*shader, progress_uniform.c_str(), *progress) || any;
    return any;
  }
};

// Glass: what is already behind the widget, blurred where the widget is.
// Distinct from HasBlur above, which queues the widget's own rect for an
// app post pass and is resolved by nobody in the renderer.
struct HasBackdropBlur : BaseComponent {
  BackdropBlur material;
};

struct HasShader : BaseComponent {
  graphics::ShaderType *shader = nullptr;
  // Shared because ComponentConfig is copied freely and the uniform bytes
  // should not be; the command buffer points at this for one frame.
  std::shared_ptr<const ElementShader> effect;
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

// Insets from an element's own box, CSS order, plus a soft edge measured
// inward. A reveal grows the box back to zero insets; the feather is what
// stops the edge reading as a hard wipe.
struct ClipInset {
  float top = 0.f;
  float right = 0.f;
  float bottom = 0.f;
  float left = 0.f;
  float feather = 0.f;
  [[nodiscard]] RectangleType apply(RectangleType r) const {
    return {r.x + left, r.y + top, std::max(0.f, r.width - left - right),
            std::max(0.f, r.height - top - bottom)};
  }
};

struct HasUIModifiers : BaseComponent {
  float scale = 1.0f;
  // Per-axis scale, multiplied by `scale`. A card that squashes on press
  // and a drawer that grows from one edge both need the axes apart.
  float scale_x = 1.0f;
  float scale_y = 1.0f;
  float translate_x = 0.f;
  float translate_y = 0.f;
  float rotation = 0.f; // Rotation in degrees
  float skew_x = 0.f;   // Degrees, CSS skewX
  float skew_y = 0.f;
  float rotate_x = 0.f; // Degrees: positive sends the top away
  float rotate_y = 0.f; // Degrees: positive sends the right edge away
  // Eye distance in pixels for rotate_x/rotate_y. 0 is orthographic.
  float perspective = 0.f;
  std::optional<ClipInset> clip_inset;
  // Applied outside everything above, in layout space. Layout animation
  // owns this: a FLIP correction has to sit outside a widget's own
  // rotation and tilt, and no combination of the fields above can say
  // that once a rotation is involved.
  std::optional<Transform2D> layout_transform;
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
  [[nodiscard]] float total_scale_x() const { return scale * scale_x; }
  [[nodiscard]] float total_scale_y() const { return scale * scale_y; }
  [[nodiscard]] bool has_scale() const {
    return total_scale_x() != 1.0f || total_scale_y() != 1.0f;
  }

  // This element's own transform of its layout space, in the order the
  // rect path always used, with the new steps in the middle: scale, then
  // skew, then the tilt, then rotation, all about the origin, then
  // translation. Keeping the old order round them is what lets a
  // scaled-and-rotated panel land where the old maths put its box while
  // its contents finally follow.
  [[nodiscard]] Transform2D local_transform(RectangleType rect) const {
    const Vector2Type pivot{rect.x + rect.width * origin_x,
                            rect.y + rect.height * origin_y};
    Transform2D t = Transform2D::scaling(total_scale_x(), total_scale_y());
    if (skew_x != 0.f || skew_y != 0.f)
      t = Transform2D::skew_deg(skew_x, skew_y) * t;
    if (rotate_x != 0.f || rotate_y != 0.f)
      t = Transform2D::perspective_deg(rotate_x, rotate_y, perspective) * t;
    if (rotation != 0.f)
      t = Transform2D::rotation_deg(rotation) * t;
    const Transform2D own = Transform2D::translation(translate_x, translate_y) *
                            Transform2D::about(pivot, t);
    return layout_transform ? *layout_transform * own : own;
  }

  RectangleType apply_modifier(RectangleType rect) const {
    // Apply scale first
    if (has_scale()) {
      float px = rect.x + rect.width * origin_x;
      float py = rect.y + rect.height * origin_y;
      float new_w = rect.width * total_scale_x();
      float new_h = rect.height * total_scale_y();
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


// The tilt #103 named as one call. It isn't a second transform system:
// with_perspective(rx, ry, distance) writes these values into
// HasUIModifiers, and the renderer paints the one Transform2D chain.
// This record stays because callers and tests can ask what tilt they
// declared, and these helpers delegate to that same homography.
struct PerspectiveTransform {
  float rotate_x_deg = 0.f;
  float rotate_y_deg = 0.f;
  float distance = 900.f;
  float origin_x = 0.5f;
  float origin_y = 0.5f;
  bool operator==(const PerspectiveTransform &) const = default;
  [[nodiscard]] Transform2D to_transform(RectangleType rect) const {
    return Transform2D::about(
        {rect.x + rect.width * origin_x, rect.y + rect.height * origin_y},
        Transform2D::perspective_deg(rotate_x_deg, rotate_y_deg, distance));
  }
};

inline std::optional<Vector2Type>
perspective_project(RectangleType rect, const PerspectiveTransform &t,
                    Vector2Type point) {
  if (t.distance <= 0.f)
    return std::nullopt;
  const Transform2D m = t.to_transform(rect);
  const float w = m.m[6] * point.x + m.m[7] * point.y + m.m[8];
  if (!std::isfinite(w) || w <= 1.f / t.distance)
    return std::nullopt;
  return m.try_map(point);
}

inline std::optional<Vector2Type>
perspective_unproject(RectangleType rect, const PerspectiveTransform &t,
                      Vector2Type screen) {
  if (t.distance <= 0.f)
    return std::nullopt;
  const Transform2D m = t.to_transform(rect);
  const Transform2D tilt = Transform2D::perspective_deg(
      t.rotate_x_deg, t.rotate_y_deg, t.distance);
  if (std::abs(tilt.m[0] * tilt.m[4] - tilt.m[1] * tilt.m[3]) < 1e-6f)
    return std::nullopt; // edge-on
  const auto inv = m.inverse();
  if (!inv)
    return std::nullopt;
  const auto point = inv->try_map(screen);
  if (!point || !perspective_project(rect, t, *point))
    return std::nullopt;
  return point;
}

struct HasPerspective : BaseComponent {
  PerspectiveTransform transform;
};

// A polygon clip for one subtree, points normalized to the box (0,0 is its
// top-left, values outside 0..1 are fine, which is how a sweep front moves
// past the edge). The renderer paints the subtree offscreen and composites
// only the polygon; hit testing asks the same polygon, so clipped-away
// corners don't take clicks.
struct ClipPath {
  std::vector<Vector2Type> points;
};

inline bool clip_path_contains(const std::vector<Vector2Type> &points,
                               Vector2Type p) {
  bool inside = false;
  for (size_t i = 0, j = points.empty() ? 0 : points.size() - 1;
       i < points.size(); j = i++) {
    const Vector2Type a = points[i], b = points[j];
    if ((a.y > p.y) != (b.y > p.y) &&
        p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x)
      inside = !inside;
  }
  return inside;
}

struct HasClipPath : BaseComponent {
  ClipPath path;
  // Screen-sized, cached on the entity so an animated sweep doesn't
  // allocate a framebuffer per frame.
  std::shared_ptr<RenderTarget> target;
};

// Where a travelling focus ring currently is, in world space. The ui_motion
// bridge springs it and writes it here; the renderer stays animation-free and
// simply believes it when it is present.
struct HasTravelingFocusRing : BaseComponent {
  RectangleType rect{};
};

struct HasHitExpand : BaseComponent {
  float pad_x = 0.f;
  float pad_y = 0.f;
};

enum struct ShadowStyle {
  Hard,     // Sharp offset shadow (retro/flat design)
  Soft,     // Layered rectangles, sized by a total spread
  Gaussian  // One blurred mask, sized the way a design token is
};

// Shadow configuration (plain struct like Margin/Padding)
//
// The two blurs are not spelled the same way, because they are not the same
// number. `layered_spread` is what Soft always meant by blur_radius: the
// total distance its rectangles grow, half of it a side. A Gaussian stores
// sigma, and Shadow::gaussian takes a CSS box-shadow blur radius, which is
// twice sigma -- the standardized case, and the number Figma exports. CSS
// filter: blur() and SVG use sigma directly, and Apple specifies no relation
// at all for CALayer's shadowRadius, so gaussian_sigma is there for a caller
// whose token came from one of those. TextShadow::blur_radius is a sigma
// despite its name; renaming that is a follow-up, not this change.
struct Shadow {
  ShadowStyle style = ShadowStyle::Soft;
  float offset_x = 4.0f;
  float offset_y = 4.0f;
  float layered_spread = 8.0f; // Soft only
  Color color = Color{0, 0, 0, 80};
  float blur_sigma = 0.0f; // Gaussian only, logical pixels
  float spread = 0.0f;     // Gaussian only, per side, may be negative

  float sigma() const {
    return std::isfinite(blur_sigma) ? std::clamp(blur_sigma, 0.0f, 128.0f)
                                     : 0.0f;
  }
  float spread_px() const {
    return std::isfinite(spread) ? std::clamp(spread, -512.0f, 512.0f) : 0.0f;
  }

  static Shadow hard(float ox = 4.0f, float oy = 4.0f,
                     Color c = Color{0, 0, 0, 120}) {
    return Shadow{ShadowStyle::Hard, ox, oy, 0.0f, c};
  }

  static Shadow soft(float ox = 4.0f, float oy = 6.0f,
                     float layered_spread = 12.0f,
                     Color c = Color{0, 0, 0, 60}) {
    return Shadow{ShadowStyle::Soft, ox, oy, layered_spread, c};
  }

  static Shadow gaussian_sigma(float ox, float oy, float sigma, Color c,
                               float spread = 0.0f) {
    Shadow out{ShadowStyle::Gaussian, ox, oy, 0.0f, c};
    out.blur_sigma = sigma;
    out.spread = spread;
    return out;
  }
  // A CSS/Figma blur radius: blur 11 is sigma 5.5, passed through as filed.
  static Shadow gaussian(float ox, float oy, float blur_radius, Color c,
                         float spread = 0.0f) {
    return gaussian_sigma(ox, oy, blur_radius * 0.5f, c, spread);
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
enum struct BorderStyle { Solid, Dotted, Dashed };

// On, off, on, off... in logical pixels, for a border that states its own
// pattern: [3,3] on a queued bubble, [6,4] and [1,3] on element cards,
// [6,3,1,3] for dash-dot, none of which a thickness can be talked into.
// A fixed array rather than a vector, because a Border is four of these and
// a ComponentConfig carrying one is copied constantly; four pairs is more
// than any of those need, and a longer list keeps its first four.
struct BorderDashPattern {
  static constexpr size_t MAX = 8;
  std::array<float, MAX> lengths{};
  unsigned char count = 0;

  constexpr BorderDashPattern() = default;
  constexpr BorderDashPattern(std::initializer_list<float> px) {
    for (float v : px) {
      if (count >= MAX)
        break;
      lengths[count++] = v;
    }
  }
  std::span<const float> span() const { return {lengths.data(), count}; }
  // Something on and something off, reading an odd count the way SVG does.
  bool usable() const {
    if (count == 0)
      return false;
    if (count % 2 == 1)
      return std::any_of(lengths.begin(), lengths.begin() + count,
                         [](float v) { return std::isfinite(v) && v > 0.f; });
    float on = 0.f, off = 0.f;
    for (size_t i = 0; i < count; ++i)
      if (std::isfinite(lengths[i]) && lengths[i] > 0.f)
        (i % 2 == 0 ? on : off) += lengths[i];
    return on > 0.f && off > 0.f;
  }
  bool operator==(const BorderDashPattern &) const = default;
};

// Per-side border configuration
struct BorderSide {
  Color color = Color{0, 0, 0, 0};
  Size thickness = pixels(0.0f);
  BorderStyle style = BorderStyle::Solid;
  BorderDashPattern dash = {}; // Dashed only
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
  static Border all(Color color, Size thickness, BorderDashPattern dash) {
    BorderSide s{color, thickness, BorderStyle::Dashed, dash};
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
           bottom.thickness.value == left.thickness.value &&
           // Style and pattern too: a dotted top with three solid sides of
           // the same weight read as uniform and took the solid ring path,
           // so the dots the caller asked for never appeared.
           top.style == right.style && right.style == bottom.style &&
           bottom.style == left.style && top.dash == right.dash &&
           right.dash == bottom.dash && bottom.dash == left.dash &&
           // 2 design units and 2 screen pixels share a number and nothing
           // else, so a border mixing them is not uniform.
           top.thickness.dim == right.thickness.dim &&
           right.thickness.dim == bottom.thickness.dim &&
           bottom.thickness.dim == left.thickness.dim;
  }

  // Convenience accessors for uniform border (returns top side values)
  Color uniform_color() const { return top.color; }
  Size uniform_thickness() const { return top.thickness; }

  // Legacy accessors for code that assumes uniform borders
  Color color_compat() const { return top.color; }
  Size thickness_compat() const { return top.thickness; }
};

// The border a text field wears while it holds focus. Uniform on purpose:
// a focus indicator that's a different weight on each side isn't one, and a
// full optional<Border> measured 136 bytes in a config copied every frame.
// Thickness 0 is off, which doesn't mean "no edge" -- the field keeps
// whatever border or bevel it had at rest, and the caret says it has focus.
struct TextFocusBorder {
  Color color{};
  Size thickness = pixels(2.0f);
  BorderStyle style = BorderStyle::Solid;
  bool enabled() const { return thickness.value > 0.f && color.a > 0; }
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

// The edge a widget wears while the pointer is on it, and the one it wears
// while the pointer holds it down. A toolbar button is flat at rest, raised
// under the mouse and sunken under the press, and none of that is a fill --
// the hover colour was the only state the renderer could paint, so a classic
// chrome had to be hand-drawn from on_draw_fg or not exist.
//
// Each slot is optional on purpose, and the option carries meaning a plain
// Border could not: unset means "this state says nothing about this edge",
// while a set-but-empty Border{} (or a BevelStyle::None bevel) means "take
// the edge away in this state". Resolution is per edge, the way CSS cascades:
// a hover border with only a pressed bevel keeps its border while pressed,
// and a caller who wants it gone states an empty pressed border.
struct StateEdges {
  std::optional<Border> hover_border;
  std::optional<Border> pressed_border;
  std::optional<BevelBorder> hover_bevel;
  std::optional<BevelBorder> pressed_bevel;

  bool any() const {
    return hover_border || pressed_border || hover_bevel || pressed_bevel;
  }
};

struct HasStateEdges : BaseComponent {
  StateEdges edges;
  HasStateEdges() = default;
  explicit HasStateEdges(const StateEdges &e) : edges(e) {}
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

// The painted sub-parts of a compound widget: a progress fill, a slider
// track and knob, a switch knob, a radio ring and dot.
//
// These used to be child entities, four to seven per widget, and every one
// of them paid for the whole pipeline every frame -- build, children and
// visibility clears, entity mapping, layout, tab order, hit resolution, a
// render command -- to produce one rounded rectangle whose geometry is a
// function of its owner's rect and a value the owner already holds. A
// scrollbar and a checkbox mark never worked that way; now these don't
// either. HasCircularProgressState above is the same idea for a ring.
//
// Only boxes live here. Text that needs measuring keeps an entity (a
// slider's on-handle value), and so does anything a person can click,
// focus or tab to. The value is the one the widget built with, not the
// live one: layout has already run when a drag changes it, so the child
// entities this replaces also moved on the next frame.
struct WidgetPartStyle {
  Color color{0, 0, 0, 0};
  std::bitset<4> corners;
  float roundness = 0.5f;
  std::optional<float> radius_px;
  std::optional<CornerRadii> corner_radii;
  CornerCurve corner_curve = CornerCurve::Circular;
  int segments = 8;
  // inherit_from() copies a caller's border onto every part, so a bordered
  // slider really did draw a border around its knob. Keeping it here is
  // what makes the pixels match rather than merely look tidier.
  std::optional<Border> border;
  float opacity = 1.f;
};

struct HasWidgetParts : BaseComponent {
  enum class Kind { ProgressBar, Slider, ToggleKnob, RadioMark };
  Kind kind = Kind::ProgressBar;
  float value = 0.f; // fraction, slider value, or switch animation
  bool styled = false;
  bool selected = false;
  bool has_fill = false;
  Size knob_size = pixels(16.f);
  Size track_thickness = pixels(8.f);
  WidgetPartStyle track;
  WidgetPartStyle fill;
  WidgetPartStyle handle;
  WidgetPartStyle dash;
  float fill_from = 0.f;
  std::optional<RectangleType> handle_rect; // relative to owner
  float ring_size = 24.f, dot_size = 14.f;
  float dot_scale = 1.f, dash_scale = 1.f;
  bool show_dash = true, animated_marks = false;
  std::string track_name, fill_name, handle_name, dash_name;

  // A widget can change kind or style between frames, and stale parts from
  // the last one must not survive it.
  void reset(Kind k) {
    kind = k;
    value = 0.f;
    styled = selected = has_fill = false;
    knob_size = pixels(16.f);
    track_thickness = pixels(8.f);
    track = fill = handle = dash = WidgetPartStyle{};
    fill_from = 0.f;
    handle_rect.reset();
    ring_size = 24.f; dot_size = 14.f;
    dot_scale = dash_scale = 1.f;
    show_dash = true; animated_marks = false;
    track_name.clear(); fill_name.clear();
    handle_name.clear(); dash_name.clear();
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
  static constexpr float NEVER = 1.0e6f;
  float seconds_since_activity = NEVER;
  // The pointer is over the view this frame. Written by the scroll input
  // system, which is the one place that already knows, and read by the
  // renderer in the same frame.
  bool pointer_over = false;

  void note_activity() { seconds_since_activity = 0.f; }
  [[nodiscard]] bool ever_active() const {
    return seconds_since_activity < NEVER;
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
  // Applied by the next virtual_list build, which alone knows the resolved
  // viewport, scale, gap and padding needed to place the row.
  std::optional<size_t> virtual_reveal_row;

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
  // Per wheel notch, as a Size like the bar beside it: pixels(20) is what
  // the float always meant, and h720(20) is now sayable. An Adaptive view
  // resolves pixels at its ui_scale, which is the point of the type.
  Size scroll_speed = pixels(20.0f);
  Size scroll_speed_precise = pixels(20.0f);
  // Fraction of the remaining distance covered per 60fps frame. 1.0 (default)
  // snaps, matching the behaviour before smoothing existed; ~0.25 glides.
  float scroll_smoothing = 1.0f;
  // The same glide stated as seconds instead of a per-frame fraction: after
  // one time constant the view has covered 63% of the distance, at any
  // refresh rate. Set, it wins over scroll_smoothing.
  std::optional<float> scroll_time_constant_s;
  // Opt-in physics. Momentum gives the offset a real velocity (px/s) and a
  // critically damped spring toward the target, so a notch carries and then
  // decays instead of merely lerping; rubber banding lets a wheel push past
  // an end with resistance before that spring brings it back. Both off by
  // default, and a view that sets neither moves exactly as it did.
  bool scroll_momentum = false;
  bool rubber_band = false;
  Vector2Type scroll_velocity = {0, 0};
  bool scroll_gliding = false; // a glide_to is in flight
  // A trackpad delta is already smoothed by the OS, including its own
  // momentum tail. Opt in and precise deltas land directly, while notched
  // wheels keep the smoothing or momentum the view asked for.
  bool trackpad_bypasses_smoothing = false;
  // PageUp/PageDown/Home/End, when focus is in here or the pointer is over
  // it. Opt-in, because those keys belong to whatever the app already
  // bound them to until a view asks.
  bool keyboard_scroll = false;
  // A gradient into this colour at each edge that still hides content.
  // Zero (the default) draws nothing; no colour means the theme background.
  Size scroll_edge_fade = pixels(0.f);
  std::optional<ColorType> scroll_edge_fade_color;
  // The bar you grab need not be the bar you see, and by default it isn't:
  // hit h720(16) against a drawn h720(6), growing inward from the edge.
  // The bar you see may also widen on hover, which stays opt-in.
  std::optional<Size> scrollbar_hit_thickness = h720(16.f);
  std::optional<Size> scrollbar_hover_thickness;
  bool scrollbar_hovered_vertical = false;
  bool scrollbar_hovered_horizontal = false;
  // Hooks, fired by the scroll system after the ease, never during layout.
  // on_enter_viewport hears about direct children only: a grandchild
  // entering is its own parent's business.
  std::function<void(EntityID)> on_enter_viewport;
  std::function<void(Vector2Type)> on_scroll_progress;
  std::vector<EntityID> viewport_children;
  Vector2Type last_scroll_progress = {-1.f, -1.f};

  // 0 at the start, 1 at the end, 0 where nothing overflows. The offset,
  // not the target: a progress bar should move with what is on screen.
  [[nodiscard]] Vector2Type scroll_progress() const {
    const auto axis = [](float offset, float limit) {
      return limit > 0.f ? std::clamp(offset / limit, 0.f, 1.f) : 0.f;
    };
    return {axis(scroll_offset.x, viewport_size ? right_offset() : 0.f),
            axis(scroll_offset.y, viewport_size ? bottom_offset() : 0.f)};
  }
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
  explicit HasScrollView(float speed) : scroll_speed(pixels(speed)) {}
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
  // A jump on one axis leaves the other axis's velocity, glide and rubber
  // stretch alone.
  void scroll_to_top() { jump_to({scroll_offset.x, 0.f}, false, true); }
  void scroll_to_bottom() {
    jump_to({scroll_offset.x, bottom_offset()}, false, true);
  }
  void scroll_to_left() { jump_to({0.f, scroll_offset.y}, true, false); }
  void scroll_to_right() {
    jump_to({right_offset(), scroll_offset.y}, true, false);
  }

  // Jump to a content offset in one call, on both axes at once. Clamped to
  // the measured extents; an unmeasured view takes the raw value and clamps
  // on its first measure (same sentinel rule as the ends).
  void scroll_to(Vector2Type offset) { jump_to(offset); }

  // One axis only, for a minimap scrub that must not kill the other axis's
  // momentum or rubber stretch.
  void scroll_to_axis(Axis axis, float offset) {
    if (axis == Axis::X)
      jump_to({offset, scroll_offset.y}, true, false);
    else
      jump_to({scroll_offset.x, offset}, false, true);
  }

private:
  void jump_to(Vector2Type offset, bool x = true, bool y = true) {
    const Vector2Type before = scroll_offset;
    if (x) {
      scroll_offset.x = scroll_target.x = last_eased_offset.x = offset.x;
      scroll_velocity.x = 0.f;
    }
    if (y) {
      scroll_offset.y = scroll_target.y = last_eased_offset.y = offset.y;
      scroll_velocity.y = 0.f;
    }
    clamp_scroll();
    // The jumped axes mean the position they name, rubber or not.
    if (viewport_size.has_value()) {
      if (x)
        scroll_offset.x = std::clamp(scroll_offset.x, 0.f, right_offset());
      if (y)
        scroll_offset.y = std::clamp(scroll_offset.y, 0.f, bottom_offset());
      last_eased_offset = scroll_offset;
    }
    if (scroll_offset.x == scroll_target.x &&
        scroll_offset.y == scroll_target.y)
      scroll_gliding = false;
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

  // Animate to a content offset. Unlike scroll_to this only moves the
  // target, and unlike writing the target by hand it animates even on a
  // view whose smoothing snaps. Velocity carries across a retarget, so
  // changing your mind mid-glide bends the path instead of restarting it.
  // Instant motion lands it on the next ease_scroll.
  void glide_to(Vector2Type offset) {
    scroll_target = offset;
    if (viewport_size.has_value()) {
      scroll_target.x = std::clamp(scroll_target.x, 0.f, right_offset());
      scroll_target.y = std::clamp(scroll_target.y, 0.f, bottom_offset());
    }
    scroll_gliding = true;
    // A keyboard page is scrolling on the frame it is asked for, not only
    // once the next ease moves something.
    if (scroll_offset.x != scroll_target.x ||
        scroll_offset.y != scroll_target.y)
      note_scroll_activity();
    frame_loop::request_frame();
  }

  // Clamp the target to valid bounds, and the offset too unless this view
  // rubber-bands. That exception is the whole feature: the content measure
  // clamps every frame, so a rubber view whose offset got clamped here
  // would never paint a single stretched frame. `force_offset` is for the
  // jumps, which mean the position they name.
  void clamp_scroll(bool force_offset = false) {
    // Unmeasured has no bounds, and clamping to a zero viewport would pin
    // the offset to the top before the first layout.
    if (!viewport_size.has_value())
      return;
    const float max_y = bottom_offset(), max_x = right_offset();
    scroll_target.y = std::clamp(scroll_target.y, 0.0f, max_y);
    scroll_target.x = std::clamp(scroll_target.x, 0.0f, max_x);
    if (force_offset || !rubber_band) {
      scroll_offset.y = std::clamp(scroll_offset.y, 0.0f, max_y);
      scroll_offset.x = std::clamp(scroll_offset.x, 0.0f, max_x);
    }
    // Clamping is our own edit, not a caller's, so do not let the next ease
    // mistake it for one and drag the target back out of bounds.
    last_eased_offset = scroll_offset;
  }

  // The spring/glide rate, in 1/s. A stated time constant wins; smoothing
  // converts exactly (-60 ln(1-s) is the rate its per-frame fraction already
  // described); a snapping view that asks for momentum or a glide gets the
  // rate of the 0.25 the smoothing comment has always suggested.
  [[nodiscard]] float scroll_rate() const {
    if (scroll_time_constant_s && *scroll_time_constant_s > 0.f)
      return 1.f / *scroll_time_constant_s;
    const float s = scroll_smoothing > 0.f && scroll_smoothing < 1.f
                        ? scroll_smoothing
                        : 0.25f;
    return -60.f * std::log(1.f - s);
  }

  // One wheel step on one axis, in pixels, returning what this view could
  // not use. Routing owns the chaining; the view owns what taking a delta
  // means, because momentum, rubber and the trackpad bypass all differ in
  // exactly that and a second copy in the router would drift from this one.
  float apply_scroll_delta(float &offset, float &target, float &velocity,
                           float limit, float extent, float delta_px,
                           bool precise) {
    const float reached = std::clamp(target + delta_px, 0.f, limit);
    const float used = reached - target;
    float excess = delta_px - used;
    target = reached;
    if (precise && trackpad_bypasses_smoothing) {
      // No second easing over the OS's own. Keep any stretch the view is
      // already showing on this side; the excess below still applies.
      if (excess == 0.f || (excess > 0.f) != (offset > reached))
        offset = reached;
      velocity = 0.f;
    } else if (scroll_momentum) {
      // Impulse, not assignment: notches in quick succession add up, and a
      // notch against the motion brakes it. used*rate is the impulse whose
      // critically damped spring arrives without overshoot from rest.
      velocity += used * scroll_rate();
    }
    if (excess != 0.f && rubber_band && extent > 0.f) {
      offset = rubber_push(offset, reached, excess, extent);
      last_eased_offset = scroll_offset; // ours, not a caller edit
      frame_loop::request_frame();
      excess = 0.f; // a rubber view absorbs the edge instead of chaining
    }
    return excess;
  }

  // iOS's rubber-band curve, and its inverse so successive pushes
  // accumulate on the unresisted distance: the second identical flick at
  // an edge stretches visibly less than the first.
  static float rubber_displacement(float raw, float extent) {
    return (1.f - 1.f / (raw * 0.55f / extent + 1.f)) * extent;
  }
  static float rubber_push(float offset, float bound, float excess,
                           float extent) {
    const float sign = excess > 0.f ? 1.f : -1.f;
    float push = std::abs(excess);
    // A view still easing toward the end spends the excess getting there
    // first. Stretching from the bound regardless would teleport it.
    const float gap = std::max(0.f, sign * (bound - offset));
    const float to_bound = std::min(push, gap);
    offset += sign * to_bound;
    push -= to_bound;
    if (push <= 0.f)
      return offset;
    const float shown = std::clamp(sign * (offset - bound), 0.f, extent * 0.95f);
    const float raw = extent / 0.55f * shown / (extent - shown) + push;
    return bound + sign * rubber_displacement(raw, extent);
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
      scroll_velocity = {0, 0};
      scroll_gliding = false;
      // A rubber view keeps the stretch and springs back to the bound.
      if (rubber_band && viewport_size.has_value())
        clamp_scroll();
      activity.note_activity();
    }
    if (motion::is_instant()) {
      if (rubber_band && viewport_size.has_value())
        clamp_scroll();
      if (scroll_offset.x != scroll_target.x ||
          scroll_offset.y != scroll_target.y)
        activity.note_activity();
      scroll_offset = scroll_target;
      scroll_velocity = {0, 0};
      scroll_gliding = false;
      last_eased_offset = scroll_offset;
      return;
    }
    dt = std::max(dt, 0.f);
    const float limit_x = viewport_size ? right_offset() : 1e9f;
    const float limit_y = viewport_size ? bottom_offset() : 1e9f;
    const Vector2Type before = scroll_offset;
    ease_axis(scroll_offset.x, scroll_target.x, scroll_velocity.x, limit_x, dt);
    ease_axis(scroll_offset.y, scroll_target.y, scroll_velocity.y, limit_y, dt);
    // Momentum, a glide and a rubber spring all count for as long as they
    // move, or the bar would fade while the list was still travelling.
    if (scroll_offset.x != before.x || scroll_offset.y != before.y)
      activity.note_activity();
    last_eased_offset = scroll_offset;
    if (scroll_offset.x == scroll_target.x &&
        scroll_offset.y == scroll_target.y)
      scroll_gliding = false;
    else
      frame_loop::request_frame(); // an on-demand loop must see it finish
  }

  void ease_axis(float &offset, float target, float &velocity, float limit,
                 float dt) const {
    const bool stretched = rubber_band && (offset < 0.f || offset > limit);
    if (scroll_momentum || scroll_gliding || stretched) {
      // Critically damped, solved rather than stepped, so a long frame
      // cannot make it unstable and 60/120Hz land together. Same closed
      // form as motion::spring_solve at zeta 1, kept here because the UI
      // leaf does not include the animation plugin.
      if (dt <= 0.f)
        return;
      const float w = scroll_rate();
      const float d0 = offset - target;
      const float c = velocity + w * d0;
      const float decay = std::exp(-w * dt);
      offset = target + decay * (d0 + c * dt);
      velocity = decay * (velocity - w * c * dt);
      if (std::abs(offset - target) < 0.5f && std::abs(velocity) < 10.f) {
        offset = target;
        velocity = 0.f;
      }
      return;
    }
    if (!scroll_time_constant_s &&
        (scroll_smoothing >= 1.0f || scroll_smoothing <= 0.0f)) {
      offset = target;
      velocity = 0.f;
      return;
    }
    // Elapsed time, not frames: the glide takes the same wall-clock time on
    // a 120Hz display as on a 60Hz one. Velocity is what actually happened,
    // so a smoothed view can still answer how fast it is moving.
    const float before = offset;
    const float alpha = 1.0f - std::exp(-scroll_rate() * dt);
    const float d = target - offset;
    offset = d > -0.5f && d < 0.5f ? target : offset + d * alpha;
    velocity = dt > 0.f && offset != target ? (offset - before) / dt : 0.f;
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

// What a config can say about a scroll view. Every field is optional
// because immediate mode rebuilds the config each frame: a view that states
// only its rubber band must not reset the smoothing the app set on the
// entity, and a plain default could not be told from an opinion.
struct ScrollOptions {
  std::optional<float> smoothing;
  std::optional<float> time_constant_s;
  std::optional<bool> momentum;
  std::optional<bool> rubber_band;
  std::optional<bool> trackpad_bypasses_smoothing;
  std::optional<bool> keyboard_scroll;
  std::optional<bool> invert_scroll;
  std::optional<size_t> sync_group;
  std::optional<Size> speed;
  std::optional<Size> speed_precise;
  std::optional<Size> edge_fade;
  std::optional<ColorType> edge_fade_color;
  std::optional<Size> scrollbar_hit_thickness;
  std::optional<Size> scrollbar_hover_thickness;
  std::function<void(EntityID)> on_enter_viewport;
  std::function<void(Vector2Type)> on_scroll_progress;

  void apply_to(HasScrollView &sv) const {
    if (smoothing) sv.scroll_smoothing = *smoothing;
    if (time_constant_s) sv.scroll_time_constant_s = time_constant_s;
    if (momentum) sv.scroll_momentum = *momentum;
    if (rubber_band) sv.rubber_band = *rubber_band;
    if (trackpad_bypasses_smoothing)
      sv.trackpad_bypasses_smoothing = *trackpad_bypasses_smoothing;
    if (keyboard_scroll) sv.keyboard_scroll = *keyboard_scroll;
    if (invert_scroll) sv.invert_scroll = *invert_scroll;
    if (sync_group) sv.sync_group = *sync_group;
    if (speed) sv.scroll_speed = *speed;
    if (speed_precise) sv.scroll_speed_precise = *speed_precise;
    if (edge_fade) sv.scroll_edge_fade = *edge_fade;
    if (edge_fade_color) sv.scroll_edge_fade_color = edge_fade_color;
    if (scrollbar_hit_thickness) sv.scrollbar_hit_thickness = scrollbar_hit_thickness;
    if (scrollbar_hover_thickness) sv.scrollbar_hover_thickness = scrollbar_hover_thickness;
    if (on_enter_viewport) sv.on_enter_viewport = on_enter_viewport;
    if (on_scroll_progress) sv.on_scroll_progress = on_scroll_progress;
  }
  // Stated fields win one by one, so an override that names one thing does
  // not drop the rest of the base config's scroll opinions.
  void merge_from(const ScrollOptions &o) {
    if (o.smoothing) smoothing = o.smoothing;
    if (o.time_constant_s) time_constant_s = o.time_constant_s;
    if (o.momentum) momentum = o.momentum;
    if (o.rubber_band) rubber_band = o.rubber_band;
    if (o.trackpad_bypasses_smoothing) trackpad_bypasses_smoothing = o.trackpad_bypasses_smoothing;
    if (o.keyboard_scroll) keyboard_scroll = o.keyboard_scroll;
    if (o.invert_scroll) invert_scroll = o.invert_scroll;
    if (o.sync_group) sync_group = o.sync_group;
    if (o.speed) speed = o.speed;
    if (o.speed_precise) speed_precise = o.speed_precise;
    if (o.edge_fade) edge_fade = o.edge_fade;
    if (o.edge_fade_color) edge_fade_color = o.edge_fade_color;
    if (o.scrollbar_hit_thickness) scrollbar_hit_thickness = o.scrollbar_hit_thickness;
    if (o.scrollbar_hover_thickness) scrollbar_hover_thickness = o.scrollbar_hover_thickness;
    if (o.on_enter_viewport) on_enter_viewport = o.on_enter_viewport;
    if (o.on_scroll_progress) on_scroll_progress = o.on_scroll_progress;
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

/// A card over rows [first, last) of a virtual list. The rows stay siblings
/// and stay culled; no container entity exists for the card, in the window
/// or out of it. Sizes are in the list's row units, like its row heights.
struct VirtualRowRegion {
  size_t first = 0;
  size_t last = 0;
  Color border_color{0, 0, 0, 0};
  float border_thickness = 1.f;
  float corner_radius = 0.f;
  std::bitset<4> corners = std::bitset<4>().set();
  float left_inset = 0.f;
  float right_inset = 0.f;
  std::optional<Color> background;
};

// Geometry is relative to a built row, the one rect layout is guaranteed to
// have placed correctly whatever the list's padding, gap and spacer did.
struct VirtualRowRegionGeometry {
  EntityID anchor = -1;
  float top = 0.f;
  float height = 0.f;
  float left_inset = 0.f;
  float right_inset = 0.f;
};

struct BuiltVirtualRowRegion {
  VirtualRowRegionGeometry geometry;
  Color border_color{0, 0, 0, 0};
  float border_thickness = 0.f;
  float corner_radius = 0.f;
  std::bitset<4> corners = std::bitset<4>().set();
  std::optional<Color> background;
};

struct HasVirtualRowRegions : BaseComponent {
  std::vector<VirtualRowRegion> regions;
  std::vector<BuiltVirtualRowRegion> built;
};

struct HasVirtualRowRegionClip : BaseComponent {
  VirtualRowRegionGeometry geometry;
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
  // What the pointer gets, anchored on the same edge and growing inward.
  RectangleType hit_track{};
  RectangleType hit_begin_button{};
  RectangleType hit_end_button{};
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
  float arrow_step = 0.f; // stated, else the resolved scroll_speed
  // Button length along the bar. Base thickness, kept apart so hover
  // widening the drawn bar doesn't move the track under a drag.
  float arrow_length = 0.f;
  float hit_thickness = 0.f;
  float hover_thickness = 0.f;
};
inline ScrollbarMetrics scrollbar_metrics(const HasScrollView &scroll,
                                          ScalingMode mode, float screen_h,
                                          float ui_scale = 1.f,
                                           float screen_w = -1.f) {
  const auto px = [&](const Size &size) {
    return resolve_to_pixels(size, screen_h, mode, ui_scale,
                               screen_h, screen_w);
  };
  const auto opt = [&](const std::optional<Size> &size, float fallback) {
    return size ? px(*size) : fallback;
  };
  const float thickness = px(scroll.scrollbar_thickness);
  ScrollbarMetrics m;
  m.thickness = thickness;
  m.min_thumb = px(scroll.scrollbar_min_thumb);
  m.track_inset_begin = px(scroll.scrollbar_track_inset_begin);
  m.track_inset_end = px(scroll.scrollbar_track_inset_end);
  m.track_inset_edge = px(scroll.scrollbar_track_inset_edge);
  m.thumb_inset = px(scroll.scrollbar_thumb_inset);
  m.arrow_buttons = scroll.scrollbar_arrow_buttons;
  m.arrow_step = opt(scroll.scrollbar_arrow_step, px(scroll.scroll_speed));
  m.arrow_length = thickness;
  m.hit_thickness =
      std::max(thickness, opt(scroll.scrollbar_hit_thickness, thickness));
  m.hover_thickness = opt(scroll.scrollbar_hover_thickness, thickness);
  return m;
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
  // Arrow buttons are square at the stated thickness. A bar too short for
  // both buttons and a usable track drops the buttons rather than
  // shrinking them into targets nobody can hit.
  const float stated = m.arrow_length > 0.f ? m.arrow_length : thickness;
  const float arrow_len =
      m.arrow_buttons && track_len >= stated * 2.f + 8.f ? stated : 0.f;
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

  const float hit = std::max(thickness, m.hit_thickness);
  g.visible = true;
  if (vertical) {
    g.track = {view.x + view.width - edge - thickness, view.y + track_begin,
               thickness, track_len};
    g.thumb = {g.track.x + thumb_inset, g.track.y + progress * travel,
               thumb_thickness, len};
    // Anchored on the drawn track's outer edge, insets included, and
    // growing inward. The track only: the buttons beside it carry their
    // own widened hit rects below.
    g.hit_track = {g.track.x + g.track.width - hit, g.track.y, hit,
                   g.track.height};
  } else {
    g.track = {view.x + track_begin, view.y + view.height - edge - thickness,
               track_len, thickness};
    g.thumb = {g.track.x + progress * travel, g.track.y + thumb_inset, len,
               thumb_thickness};
    g.hit_track = {g.track.x, g.track.y + g.track.height - hit, g.track.width,
                   hit};
  }
  if (arrow_len > 0.f && vertical) {
    g.begin_button = {g.track.x, view.y + begin, thickness, arrow_len};
    g.end_button = {g.track.x, g.track.y + g.track.height, thickness,
                    arrow_len};
    g.hit_begin_button = {g.hit_track.x, g.begin_button.y, hit, arrow_len};
    g.hit_end_button = {g.hit_track.x, g.end_button.y, hit, arrow_len};
  } else if (arrow_len > 0.f) {
    g.begin_button = {view.x + begin, g.track.y, arrow_len, thickness};
    g.end_button = {g.track.x + g.track.width, g.track.y, arrow_len,
                    thickness};
    g.hit_begin_button = {g.begin_button.x, g.hit_track.y, arrow_len, hit};
    g.hit_end_button = {g.end_button.x, g.hit_track.y, arrow_len, hit};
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
// One entity standing for a whole strip of marks (hanabi #327): the slots
// the library hit-tests, the caller's items type-erased beside them, and
// the interaction the last input pass resolved. imm::strip is the API;
// this is here because HandleStrips and both renderers' custom-draw pass
// have to agree on the geometry, and neither may include the imm headers.
struct HasStrip : BaseComponent {
  struct Slot {
    float offset = 0.f;
    float extent = 0.f;
  };

  Axis axis = Axis::Y;
  // The caller's units for the whole strip, or 0 when offsets are already
  // rect() pixels. A minimap's marks are in content pixels and the rail's
  // height is not known until layout, so the scaling has to happen where
  // the final rect is, not where the items were built.
  float total = 0.f;
  std::vector<Slot> slots;
  // vector<imm::StripItem<Payload>>, retained so a strip rebuilt every
  // frame keeps its capacity. Only imm::strip<Payload> reads it back.
  std::any items;
  std::function<void(RectangleType, float)> draw_items;

  // Resolved by HandleStrips after layout, read by the draw callback in
  // the same frame and by imm::strip on the next build. Indices into the
  // items as they were when the pass ran.
  std::optional<size_t> hovered;
  std::optional<size_t> pressed; // the press edge, one pass only
  std::optional<size_t> held;    // where the held press started
  std::optional<size_t> clicked; // released on the item it started on
  // The pointer itself, 0..1 along the axis and clamped to the strip, for
  // a caller scrubbing continuously rather than item by item (a minimap).
  // Present while the strip is hot, which includes a held press dragged
  // off it -- hence the clamp, and hence held surviving a gap: the press
  // belongs to the rect, not to whichever item happened to be under it.
  std::optional<float> pointer_fraction;
  bool pointer_pressed = false; // the press edge, one pass only
  bool pointer_held = false;

  [[nodiscard]] bool slot_drawable(size_t index) const {
    if (index >= slots.size())
      return false;
    const Slot &slot = slots[index];
    return std::isfinite(slot.offset) && std::isfinite(slot.extent) &&
           slot.extent > 0.f;
  }

  // An item's rect: its slice of the strip along the axis, the whole strip
  // across it. Insetting is the draw callback's, which is the only place
  // that knows how thick a mark should look.
  [[nodiscard]] RectangleType item_rect(RectangleType strip,
                                        size_t index) const {
    const Slot &slot = slots[index];
    const float strip_extent = axis == Axis::X ? strip.width : strip.height;
    const float scale =
        total > 0.f && std::isfinite(total) ? strip_extent / total : 1.f;
    if (axis == Axis::X)
      return {strip.x + slot.offset * scale, strip.y, slot.extent * scale,
              strip.height};
    return {strip.x, strip.y + slot.offset * scale, strip.width,
            slot.extent * scale};
  }

  // Which item a point in the strip's own (unrotated) frame is on. The
  // last one drawn wins an overlap, a gap is nothing, and a point outside
  // the strip is nothing however well it lines up along the axis. Linear,
  // because items need not be sorted and the draw is linear anyway.
  [[nodiscard]] std::optional<size_t> item_at(RectangleType strip,
                                              Vector2Type point) const {
    if (point.x < strip.x || point.y < strip.y ||
        point.x >= strip.x + strip.width ||
        point.y >= strip.y + strip.height)
      return std::nullopt;
    std::optional<size_t> found;
    for (size_t i = 0; i < slots.size(); ++i) {
      if (!slot_drawable(i))
        continue;
      const RectangleType r = item_rect(strip, i);
      if (point.x >= r.x && point.y >= r.y && point.x < r.x + r.width &&
          point.y < r.y + r.height)
        found = i;
    }
    return found;
  }
};

// A minimap's scrub, retained across builds: how far into the viewport
// the press grabbed, in content pixels, so dragging the viewport rect
// doesn't first jump it under the cursor.
struct HasMinimap : BaseComponent {
  float grab_offset = 0.f;
  bool scrubbing = false;
};

// Marker component that enables scissor clipping for children
// Unlike HasScrollView, this only clips without scroll functionality
struct HasClipChildren : BaseComponent { bool rotated = false; };

// A pan-and-zoom camera in raylib's Camera2D terms, kept here as plain data
// because the UI has to name one on backends that have no graphics API at
// all. There is no rotation field: a scissor cannot follow a turned camera,
// so this does not pretend to offer one.
struct WorldCamera {
  Vector2Type offset{0.f, 0.f};
  Vector2Type target{0.f, 0.f};
  float zoom = 1.f;

  [[nodiscard]] Transform2D transform() const {
    const float z = zoom == 0.f ? 1.f : zoom;
    return Transform2D::translation(offset.x, offset.y) *
           Transform2D::scaling(z, z) *
           Transform2D::translation(-target.x, -target.y);
  }
  [[nodiscard]] Vector2Type world_to_screen(Vector2Type p) const {
    return transform().map(p);
  }
  [[nodiscard]] Vector2Type screen_to_world(Vector2Type p) const {
    const float z = zoom == 0.f ? 1.f : zoom;
    return {target.x + (p.x - offset.x) / z,
            target.y + (p.y - offset.y) / z};
  }
  bool operator==(const WorldCamera &o) const {
    return offset.x == o.offset.x && offset.y == o.offset.y &&
           target.x == o.target.x && target.y == o.target.y && zoom == o.zoom;
  }
};

// The root of a panel that lives in the world pass rather than the screen
// one. Its position and size are world units, and everything under it
// inherits the camera and the z by ancestry.
struct WorldAnchor {
  WorldCamera camera;
  float z = 0.f;
};
struct HasWorldAnchor : BaseComponent, WorldAnchor {};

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
  // Applied to the source subtree for the length of the draw and put back
  // afterwards, so a lifted card tilts with its children and the card in
  // the list never learns about it. source_opacity is what the item's own
  // opacity was before a settling drop hid it; -1 leaves it alone.
  float scale = 1.f;
  float rotation = 0.f;
  bool shadow = false;
  float source_opacity = -1.f;
  explicit HasDragPreview(EntityID source_) : source(source_) {}
};

// The drag composite, opt-in per group with with_drag_motion(). The preview
// lifts and leans into the throw, the gap grows when it opens in a new
// group, siblings glide to their new places instead of jumping, and the
// dropped item flies into the gap carrying the pointer's release velocity.
// Timings are the library's own springs, so there is nothing to tune here
// except how far the lift and the lean go.
struct DragMotion {
  float lift_scale = 1.05f; // what hover_lift already uses
  float max_tilt_degrees = 4.f;
  bool shadow = true;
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

// A named drag group and who it takes drops from. No accept list means every
// group, which is what an unnamed group always did; a list is exact, so a
// group that should still reorder its own children names itself:
// with_drag_group_id("shop") + with_drag_accept_from({"shop", "loot"}).
// An empty list takes nothing, itself included.
struct HasDragGroup : BaseComponent {
  std::string id;
  std::optional<std::vector<std::string>> accept_from;
  std::optional<DragMotion> motion;
};

// Whether `target` will take an item picked up in `source`. Entities without
// a HasDragGroup (a group tagged by hand) keep the old take-everything rule.
inline bool drag_group_accepts(const Entity &source, const Entity &target) {
  if (!target.has<HasDragGroup>())
    return true;
  const auto &accept = target.get<HasDragGroup>().accept_from;
  if (!accept)
    return true;
  const std::string from =
      source.has<HasDragGroup>() ? source.get<HasDragGroup>().id : "";
  return !from.empty() &&
         std::find(accept->begin(), accept->end(), from) != accept->end();
}
inline std::string drag_group_id_of(const Entity &e) {
  return e.has<HasDragGroup>() ? e.get<HasDragGroup>().id : "";
}

// Singleton component tracking drag-and-drop state across drag_group instances.
struct DragGroupState : BaseComponent {
  struct Event {
    EntityID source_group;
    int source_index;
    EntityID target_group;
    int target_index;
    // The names from with_drag_group_id, so a screen can switch on "shop"
    // instead of holding entity ids across a rebuild. Empty when unnamed.
    std::string source_group_id;
    std::string target_group_id;
    // Where the item sat when it was pressed, where the floating preview was
    // when the pointer let go, and the gap it is landing in. Screen rects,
    // scroll and ancestor transforms included: enough to fly the item home
    // or into place without re-measuring a tree that has already moved.
    RectangleType source_rect{};
    RectangleType release_rect{};
    RectangleType target_rect{};
    // Pointer velocity at release, px/s, from the last 100ms of samples.
    // The settle spring starts with it; a screen that floats or throws the
    // item itself can do the same.
    Vector2Type release_velocity{};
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
  RectangleType drag_source_rect{};

  // The pointer is over a group that will not take this item, or over no
  // group at all. Blocked shows no spacer and cancels on release; outside
  // keeps the home gap open, as it always did, and releases as a drag-out.
  bool drop_blocked = false;
  bool pointer_outside = false;

  // Completed events for the screen to consume
  std::vector<Event> events;
  // Releases outside every group, kept apart from events because existing
  // consumers apply those as reorders. target_group is -1 and target_index
  // -1; a tab strip floats the panel, a list usually just drops the item.
  std::vector<Event> drag_outs;

  // --- the composite, all of it empty unless the source group opted in ---
  // Captured at press, so a group rebuilt without motion mid-drag cannot
  // strand a preview that is already flying.
  std::optional<DragMotion> active_motion;
  float drag_clock = 0.f;
  struct PointerSample { Vector2Type pos; float t; };
  std::vector<PointerSample> pointer_samples;
  float lift = 1.f, lift_velocity = 0.f;
  float tilt = 0.f, tilt_velocity = 0.f;
  float spacer_progress = 1.f, spacer_velocity = 0.f;
  EntityID spacer_group = -1;

  // One sibling on its way to where layout put it. Visual position and
  // velocity are the state; the applied/expected pair lets the system take
  // its own offset back off a frame that was not rebuilt, without touching
  // a transform the caller wrote.
  struct Glide {
    Vector2Type visual{};
    Vector2Type velocity{};
    Vector2Type applied{};
    Vector2Type expected{};
    bool has_applied = false;
  };
  std::unordered_map<EntityID, Glide> glides;

  // The preview is still up after release, flying to the item. The item
  // itself is in layout (the gap is real) but painted at zero opacity
  // until the preview arrives.
  bool settling = false;
  bool settle_fresh = false;
  EntityID settle_item = -1;
  Vector2Type settle_pos{}, settle_velocity{}, settle_target{};
  float settle_item_opacity = 1.f;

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
    drag_source_rect = {};
    drop_blocked = false;
    pointer_outside = false;
  }
};

} // namespace ui

} // namespace afterhours

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "text_cache.h"
#include "../../ecs.h"
#include "../../font_helper.h"
#include "../../measure_memo.h"
#include "../../logging.h"
#include "../../warn_once.h"
#include "../color.h"
#include "layout_types.h"
#include "theme.h"

namespace afterhours {

using Rectangle = RectangleType;
using vec2 = Vector2Type;

namespace ui {

struct AutoLayoutRoot : BaseComponent {};

// Layout generations. `layout_generation` names the newest invalidation a
// layout pass still owes; `laid_out_generation` names the newest one a
// completed RunAutoLayout pass has acknowledged. Only a pass advances the
// laid-out generation, once, after every root has run — never per root and
// never from an on-demand layout, so one root cannot mark another fresh.
inline std::uint64_t &layout_generation_storage() {
  static std::uint64_t v = 0;
  return v;
}

inline std::uint64_t &laid_out_generation_storage() {
  static std::uint64_t v = 0;
  return v;
}

// Set by the scope-less entry points below: the change is not attributed to
// a component, so the next pass must lay out in full instead of trusting
// the size_dirty set to describe it.
inline bool &full_layout_pending_storage() {
  static bool v = false;
  return v;
}

inline std::uint64_t layout_generation() { return layout_generation_storage(); }
inline std::uint64_t laid_out_generation() {
  return laid_out_generation_storage();
}

namespace detail {
// Bumps the owed generation without widening the scope. Repeated bumps
// before a pass collapse into the one generation that pass will
// acknowledge: there is only ever one layout outstanding.
inline void bump_layout_generation() {
  layout_generation_storage() = laid_out_generation_storage() + 1;
}
} // namespace detail

// Per-widget stamps share the generation sequence above: the stamp a
// layout writes onto a widget is the generation that layout belongs to.
// A RunAutoLayout pass issues ONE stamp for the whole pass (every root,
// and only the widgets it actually lays out — a scoped pass stamps just
// its subtrees), then acknowledges it in after(). An on-demand layout
// (AutoLayout::autolayout outside a pass, e.g. rect_now) issues its own
// stamp for the widgets it lays out but acknowledges nothing: the global
// laid-out generation, and with it layout_is_stale(), still belong to
// the next pass, which may owe other roots a layout.
inline std::uint64_t &last_issued_stamp_storage() {
  static std::uint64_t v = 0;
  return v;
}

// The stamp of the pass currently running, 0 outside one.
inline std::uint64_t &active_layout_stamp_storage() {
  static std::uint64_t v = 0;
  return v;
}

namespace detail {
inline std::uint64_t issue_layout_stamp() {
  const std::uint64_t stamp =
      std::max({layout_generation_storage(), laid_out_generation_storage(),
                last_issued_stamp_storage()}) +
      1;
  last_issued_stamp_storage() = stamp;
  return stamp;
}

// The stamp a layout running right now writes: the pass stamp inside a
// RunAutoLayout pass, a freshly issued on-demand stamp outside one.
inline std::uint64_t current_layout_stamp() {
  if (active_layout_stamp_storage() != 0)
    return active_layout_stamp_storage();
  return issue_layout_stamp();
}
} // namespace detail

// Scope-less invalidation: something changed, but not through a component
// that can name itself. The next pass re-lays out every root in full; the
// scoped fast path (all size_dirty widgets absolute) is not trusted,
// because an unattributed change is exactly what size_dirty cannot see.
// Prefer UIComponent::invalidate_layout() when the changed widget is known.
inline void invalidate_layout() {
  detail::bump_layout_generation();
  full_layout_pending_storage() = true;
}
inline bool layout_is_stale() {
  return laid_out_generation() < layout_generation();
}

struct UIComponent : BaseComponent {
  // Sentinel font names. Kept as `const char*` (not `constexpr std::string`,
  // which needs libstdc++-13 / libc++-15) so the UI plugin builds on older but
  // C++20-capable toolchains (e.g. gcc 11/12). They're only used as opaque
  // sentinels — compared against std::string and passed to load_font/enable_font
  // (which take const std::string&, so const char* converts implicitly).
  static constexpr const char *UNSET_FONT = "__unset";
  static constexpr const char *DEFAULT_FONT = "__default";
  static constexpr const char *SYMBOL_FONT = "__symbol";

  EntityID id;
  UIComponent() { init_values(); }
  explicit UIComponent(EntityID id_) : id(id_) { init_values(); }

  void init_values() {
    computed[Axis::X] = -1;
    computed[Axis::Y] = -1;

    computed_padd[Axis::X] = 0;
    computed_padd[Axis::Y] = 0;
    computed_padd[Axis::top] = 0;
    computed_padd[Axis::left] = 0;
    computed_padd[Axis::bottom] = 0;
    computed_padd[Axis::right] = 0;

    computed_margin[Axis::X] = 0;
    computed_margin[Axis::Y] = 0;
    computed_margin[Axis::top] = 0;
    computed_margin[Axis::left] = 0;
    computed_margin[Axis::bottom] = 0;
    computed_margin[Axis::right] = 0;
  }

  template <typename T, size_t axes = 2> struct AxisArray {
    std::array<T, axes> data;
    T &operator[](Axis axis) { return data[static_cast<size_t>(axis)]; }

    const T &operator[](Axis axis) const {
      return data[static_cast<size_t>(axis)];
    }

  private:
    friend std::ostream &operator<<(std::ostream &os,
                                    const AxisArray<T, axes> &p) {
      os << "AxisArray" << axes << ": ";
      for (auto d : p.data) {
        os << d << ", ";
      }
      return os;
    }
  };

  bool padding_is_default = false;
  bool size_dirty = false;
  bool laid_out = false;
  // Generation whose layout last wrote this widget's rect; 0 = never laid
  // out. Record it when reading a rect, then laid_out_since() tells
  // whether a later layout rewrote it.
  std::uint64_t laid_out_generation = 0;
  AxisArray<Size> desired;
  AxisArray<Size>
      min_size; // Minimum size constraint (Dim::None = no constraint)
  AxisArray<Size>
      max_size; // Maximum size constraint (Dim::None = no constraint)
  AxisArray<Size, 6> desired_padding;
  AxisArray<Size, 6> desired_margin;

  int render_layer = 0;

  FlexDirection flex_direction = FlexDirection::Column;
  // Row containers place flow children in reverse order (RTL mirroring).
  bool flex_row_reversed = false;
  // This component participates in RTL mirroring: padding/margin swap,
  // and an absolutely positioned element anchors from the other side.
  bool rtl_mirrored = false;
  JustifyContent justify_content = JustifyContent::FlexStart;
  AlignItems align_items = AlignItems::FlexStart;
  SelfAlign self_align =
      SelfAlign::Auto; // Override parent's align_items for this element
  FlexWrap flex_wrap = FlexWrap::NoWrap; // Controls wrapping behavior
  bool debug_wrap = false;             // Opt-in wrap debugging
  float gap = 0.f;                // Spacing between children (resolved pixels)
  Size desired_gap = pixels(0.f); // Spacing between children (unresolved)

  bool should_hide = false;
  bool was_rendered_to_screen = false;
  bool absolute = false;
  bool skip_grid_snap = false;
  bool skip_when_tabbing = false;
  std::optional<float> focus_ring_offset;
  std::optional<float> focus_ring_thickness;

  // Absolute position in pixels, set from with_absolute_position(x, y)
  // during component init. Used by autolayout to set computed_rel for
  // absolute elements so their children are positioned correctly.
  float absolute_pos_x = 0.f;
  float absolute_pos_y = 0.f;
  AbsoluteAnchor absolute_anchor = AbsoluteAnchor::LeadingTop;
  Size absolute_offset_x = pixels(0.f);
  Size absolute_offset_y = pixels(0.f);
  bool absolute_offset_is_size = false;

  // Resolved scaling mode for this component (set during creation from the
  // cascade: component override > screen context > app default).
  ScalingMode resolved_scaling_mode = ScalingMode::Proportional;
  AxisArray<float> computed;
  AxisArray<float, 6> computed_margin;
  AxisArray<float, 6> computed_padd;
  AxisArray<float> computed_rel;

  EntityID parent = -1;
  std::vector<EntityID> children;

  std::string font_name = UNSET_FONT;
  Size font_size = pixels(50.f);
  bool font_size_explicitly_set = false;
  colors::FontWeight font_weight = colors::FontWeight::Regular;

  auto &enable_font(const std::string &font_name_, Size fs,
                    bool explicit_size = false,
                    colors::FontWeight fw = colors::FontWeight::Regular) {
    font_name = font_name_;
    font_size = fs;
    font_size_explicitly_set = explicit_size;
    font_weight = fw;
    return *this;
  }

  // Float overload for backwards compatibility
  auto &enable_font(const std::string &font_name_, float fs) {
    return enable_font(font_name_, pixels(fs));
  }

  [[nodiscard]] std::string resolved_font_name() const {
    return font_name == UNSET_FONT ? std::string(DEFAULT_FONT) : font_name;
  }

  Rectangle rect() const {
    if (absolute) {
      // Absolute positioning: margins are position offsets only, don't shrink
      // size
      return Rectangle{
          .x = computed_rel[Axis::X] + computed_margin[Axis::left],
          .y = computed_rel[Axis::Y] + computed_margin[Axis::top],
          .width = fmaxf(0.f, computed[Axis::X]),
          .height = fmaxf(0.f, computed[Axis::Y]),
      };
    }
    // Flow layout: margins are external spacing (handled by
    // compute_relative_positions), not subtracted from element size.
    // computed[axis] already represents the element's own content size
    // (set by standalone / parent / children expectation, etc.),
    // so subtracting margin would incorrectly shrink the visual element.
    return Rectangle{
        .x = computed_rel[Axis::X] + computed_margin[Axis::left],
        .y = computed_rel[Axis::Y] + computed_margin[Axis::top],
        .width = fmaxf(0.f, computed[Axis::X]),
        .height = fmaxf(0.f, computed[Axis::Y]),
    };
  };

  Rectangle bounds() const {
    Rectangle rect_ = rect();
    // bounds() = the full allocation including padding (inside) and margins
    // (outside). Since rect() already gives the element's content size,
    // bounds expands by padding inward and margin outward.
    return Rectangle{
        .x = rect_.x - computed_margin[Axis::left],
        .y = rect_.y - computed_margin[Axis::top],
        .width = rect_.width + computed_padd[Axis::X] + computed_margin[Axis::X],
        .height =
            rect_.height + computed_padd[Axis::Y] + computed_margin[Axis::Y],
    };
  };

  float x() const { return rect().x; }
  float y() const { return rect().y; }
  float width() const { return rect().width; }
  float height() const { return rect().height; }

  // Positive `rw` insets, negative outsets. Float, not int: the theme's
  // focus_ring_offset is a float, and truncating it here made sub-pixel
  // offsets unreachable.
  Rectangle focus_rect(float rw = 4.f) const {
    const float inset_x = std::min(rw, std::max(0.f, (width() - 1.f) * .5f));
    const float inset_y = std::min(rw, std::max(0.f, (height() - 1.f) * .5f));
    return Rectangle{x() + inset_x, y() + inset_y, width() - 2.f * inset_x,
                     height() - 2.f * inset_y};
  }

  auto &make_absolute() {
    if (!this->absolute)
      size_dirty = true;
    this->absolute = true;
    return *this;
  }

  auto &add_child(EntityID id_) {
    if (id_ == id) {
      log_error("Adding child with id {} that matches our current id {}", id_,
                id);
    }
    children.push_back(id_);
    return *this;
  }

  auto &remove_child(EntityID id_) {
    children.erase(std::remove(children.begin(), children.end(), id_),
                   children.end());
    return *this;
  }

  auto &set_parent(EntityID id_) {
    parent = id_;
    return *this;
  }

  auto &set_parent(Entity &entity) {
    parent = entity.id;
    entity.get<UIComponent>().add_child(this->id);
    return *this;
  }

  // Scoped invalidation: this widget changed. Marks this widget (only)
  // size_dirty and owes one layout generation; the next pass may then use
  // its scoped fast path, which is sound only because every layout-affecting
  // setter below marks size_dirty too, so the dirty set is the change set.
  // A direct write to desired/min_size/max_size/absolute_pos_* bypasses the
  // setters: call this on the widget written, or ui::invalidate_layout()
  // when the written widget is not known.
  void invalidate_layout() {
    size_dirty = true;
    detail::bump_layout_generation();
  }

private:
  static bool same_size(const Size &a, const Size &b) {
    return a.dim == b.dim && a.value == b.value &&
           a.strictness == b.strictness &&
           a.screen_reference == b.screen_reference &&
           a.adaptive_pixels == b.adaptive_pixels;
  }

  void set_size_slot(Size &slot, Size s) {
    if (!same_size(slot, s))
      size_dirty = true;
    slot = s;
  }

public:
  auto &set_desired_width(Size s) {
    set_size_slot(desired[Axis::X], s);
    return *this;
  }

  auto &set_desired_height(Size s) {
    set_size_slot(desired[Axis::Y], s);
    return *this;
  }

  auto &set_min_width(Size s) {
    set_size_slot(min_size[Axis::X], s);
    return *this;
  }

  auto &set_max_width(Size s) {
    set_size_slot(max_size[Axis::X], s);
    return *this;
  }

  auto &set_min_height(Size s) {
    set_size_slot(min_size[Axis::Y], s);
    return *this;
  }

  auto &set_max_height(Size s) {
    set_size_slot(max_size[Axis::Y], s);
    return *this;
  }

  auto &set_desired_margin(Size s, Axis axis) {
    if (axis == Axis::X) {
      set_size_slot(desired_margin[Axis::left], s);
      set_size_slot(desired_margin[Axis::right], s);
      return *this;
    }
    if (axis == Axis::Y) {
      set_size_slot(desired_margin[Axis::top], s);
      set_size_slot(desired_margin[Axis::bottom], s);
      return *this;
    }
    set_size_slot(desired_margin[axis], s);
    return *this;
  }

  auto &set_desired_margin(Margin margin) {
    set_size_slot(desired_margin[Axis::top], margin.top);
    set_size_slot(desired_margin[Axis::left], margin.left);
    set_size_slot(desired_margin[Axis::bottom], margin.bottom);
    set_size_slot(desired_margin[Axis::right], margin.right);
    return *this;
  }

  auto &set_desired_padding(Size s, Axis axis) {
    padding_is_default = false;
    if (axis == Axis::X) {
      // TODO do you think this should be 5 and 5 or 10 and 10?
      // .set_desired_padding(pixels(10.f), Axis::Y)
      //
      // desired_padding[Axis::left] = half_size(s);
      // desired_padding[Axis::right] = half_size(s);
      set_size_slot(desired_padding[Axis::left], s);
      set_size_slot(desired_padding[Axis::right], s);
      return *this;
    }
    if (axis == Axis::Y) {
      set_size_slot(desired_padding[Axis::top], s);
      set_size_slot(desired_padding[Axis::bottom], s);
      return *this;
    }
    set_size_slot(desired_padding[axis], s);
    return *this;
  }

  auto &set_desired_padding(Padding padding) {
    padding_is_default = false;
    set_size_slot(desired_padding[Axis::top], padding.top);
    set_size_slot(desired_padding[Axis::left], padding.left);
    set_size_slot(desired_padding[Axis::bottom], padding.bottom);
    set_size_slot(desired_padding[Axis::right], padding.right);
    return *this;
  }

  auto &set_flex_direction(FlexDirection flex) {
    if (flex_direction != flex)
      size_dirty = true;
    flex_direction = flex;
    return *this;
  }

  auto &set_justify_content(JustifyContent jc) {
    if (justify_content != jc)
      size_dirty = true;
    justify_content = jc;
    return *this;
  }

  auto &set_align_items(AlignItems ai) {
    if (align_items != ai)
      size_dirty = true;
    align_items = ai;
    return *this;
  }

  auto &set_self_align(SelfAlign sa) {
    if (self_align != sa)
      size_dirty = true;
    self_align = sa;
    return *this;
  }

  auto &set_flex_wrap(FlexWrap fw) {
    if (flex_wrap != fw)
      size_dirty = true;
    flex_wrap = fw;
    return *this;
  }

  auto &set_debug_wrap(bool enabled) {
    debug_wrap = enabled;
    return *this;
  }

  void reset_computed_values() {
    init_values();

    computed_rel[Axis::X] = 0.f;
    computed_rel[Axis::Y] = 0.f;
  }
};

// True once a layout other than the one read at read_gen rewrote the
// widget's rect. read_gen 0 (never laid out) reads true after any layout.
inline bool laid_out_since(const UIComponent &cmp, std::uint64_t read_gen) {
  return cmp.laid_out_generation != read_gen;
}

// final so has_child_of can answer in one test instead of a dynamic_cast
// per occupied slot. Nothing derives from it, and now nothing can.
struct FontManager final : BaseComponent {
  std::string active_font = UIComponent::DEFAULT_FONT;
  std::map<std::string, Font> fonts;

  // Replacing a face under a name it already holds changes every measurement
  // taken against it, so the caches in front of measurement are dropped.
  // First loads keep them: startup registers many fonts in a row.
  void invalidate_measurements_for(const std::string &font_name) {
    if (!fonts.contains(font_name))
      return;
    measure_memo::invalidate();
    if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>())
      cache->clear();
  }

  auto &load_font(const std::string &font_name, Font font) {
    invalidate_measurements_for(font_name);
    fonts[font_name] = font;
    return *this;
  }

  auto &load_font(const std::string &font_name, const char *font_file) {
    invalidate_measurements_for(font_name);
    fonts[font_name] = load_font_from_file(font_file);
    return *this;
  }

  // Add codepoint-based font loading for CJK support
  auto &load_font_with_codepoints(const std::string &font_name,
                                  const char *font_file, int *codepoints,
                                  int codepoint_count, int size = 0) {
    if (font_name.empty()) {
      log_error("Cannot load font with empty name");
      return *this;
    }

    if (!font_file) {
      log_error("Cannot load font '{}' with null file path", font_name.c_str());
      return *this;
    }

    if (!codepoints || codepoint_count <= 0) {
      log_error("Cannot load font '{}' with invalid codepoints",
                font_name.c_str());
      return *this;
    }

    invalidate_measurements_for(font_name);
    fonts[font_name] = load_font_from_file_with_codepoints(
        font_file, codepoints, codepoint_count, size);
    return *this;
  }

  bool unload_font(const std::string &font_name) {
    auto it = fonts.find(font_name);
    if (it == fonts.end())
      return false;
    Font old = it->second;
    invalidate_measurements_for(font_name);
    fonts.erase(it);
    if (active_font == font_name)
      active_font = UIComponent::DEFAULT_FONT;
    const bool shared = std::any_of(
        fonts.begin(), fonts.end(), [&](const auto &entry) {
          return font_same_face(entry.second, old);
        });
    if (!shared)
      afterhours::unload_font(old);
    return true;
  }

  auto &set_active(const std::string &font_name) {
    if (!fonts.contains(font_name)) {
      log_warn("{} missing from font manager. Did you call load_font() on it "
               "previously?",
               font_name.c_str());
    }
    active_font = font_name;
    return *this;
  }

  // Warning and then calling .at() anyway threw on the very case the warning
  // is about, so a missing font name took the app down instead of drawing in
  // the wrong face.
  Font font_or_fallback(const std::string &name) const {
    auto it = fonts.find(name);
    if (it != fonts.end())
      return it->second;
    log_warn("{} missing from font manager. Did you call load_font() on it "
             "previously?",
             name.c_str());
    if (auto def = fonts.find(UIComponent::DEFAULT_FONT); def != fonts.end())
      return def->second;
    if (!fonts.empty())
      return fonts.begin()->second;
    return Font{};
  }

  Font get_active_font() const { return font_or_fallback(active_font); }
  Font get_font(const std::string &name) const {
    return font_or_fallback(name);
  }

  // The fallback chain above without the warning, for queries that may run
  // per codepoint and would spam it.
  Font find_font(const std::string &name) const {
    if (auto it = fonts.find(name); it != fonts.end())
      return it->second;
    if (auto def = fonts.find(UIComponent::DEFAULT_FONT); def != fonts.end())
      return def->second;
    if (!fonts.empty())
      return fonts.begin()->second;
    return Font{};
  }

  // Whether the face behind `font_name` can actually draw `codepoint`. A
  // codepoint it lacks draws nothing at all -- no box, no warning -- so this
  // is the only way to catch an invisible label before it ships.
  [[nodiscard]] bool has_glyph(const std::string &font_name,
                               uint32_t codepoint) const {
    return font_has_glyph(find_font(font_name),
                          static_cast<int>(codepoint));
  }

  [[nodiscard]] std::vector<uint32_t>
  packing_failures(const std::string &font_name) const {
    std::vector<uint32_t> failed;
    for (int cp : glyph_packing_failures(find_font(font_name)))
      failed.push_back(static_cast<uint32_t>(cp));
    return failed;
  }

  [[nodiscard]] bool has_packing_failure(const std::string &font_name) const {
    return !packing_failures(font_name).empty();
  }

  // The distinct codepoints in `text` that the face cannot draw, in order.
  [[nodiscard]] std::vector<uint32_t>
  missing_codepoints(const std::string &font_name,
                     std::string_view text) const {
    std::vector<uint32_t> missing;
    for (size_t i = 0; i < text.size();) {
      const auto lead = static_cast<unsigned char>(text[i]);
      uint32_t cp = lead;
      size_t len = 1;
      if ((lead & 0xE0) == 0xC0) {
        cp = lead & 0x1F;
        len = 2;
      } else if ((lead & 0xF0) == 0xE0) {
        cp = lead & 0x0F;
        len = 3;
      } else if ((lead & 0xF8) == 0xF0) {
        cp = lead & 0x07;
        len = 4;
      }
      if (i + len > text.size())
        len = 1;
      else
        for (size_t k = 1; k < len; k++)
          cp = (cp << 6) |
               (static_cast<unsigned char>(text[i + k]) & 0x3F);
      i += len;
      if (!has_glyph(font_name, cp) &&
          std::find(missing.begin(), missing.end(), cp) == missing.end())
        missing.push_back(cp);
    }
    return missing;
  }

  static std::string weight_suffix(colors::FontWeight w) {
    switch (w) {
    case colors::FontWeight::Light:
      return "@light";
    case colors::FontWeight::Medium:
      return "@medium";
    case colors::FontWeight::SemiBold:
      return "@semibold";
    case colors::FontWeight::Bold:
      return "@bold";
    default:
      return "";
    }
  }

  // Resolve a (base font name, weight) to a registered weight-variant font name
  // (convention: "<base>@<weight>"), falling back to the base if no variant is
  // loaded. Lets callers use with_font_weight() without every font having a
  // variant registered.
  //
  // The fallback warns. Silent, it reads as "no font weight support".
  std::string resolve_weighted(const std::string &base,
                               colors::FontWeight w) const {
    if (w == colors::FontWeight::Regular)
      return base;
    std::string key = base + weight_suffix(w);
    if (fonts.contains(key))
      return key;
    warn_once(key,
              "No font registered for '{}', drawing '{}' at its normal "
              "weight. Load the variant under that exact name to get it.",
              key, base);
    return base;
  }
};

enum struct TextAlignment {
  Left,
  Center,
  Right,
  None,
};

enum struct TextOverflow {
  Clip,     // Default: text is clipped at container boundary
  Ellipsis, // Text is truncated with "..." when it overflows
  Wrap,     // Text wraps to multiple lines to fit the container width
};

// One styled run of text within a styled label.
//
// `weight` resolves against the FontManager as base + "@bold" etc., falling
// back to the base face when that variant was never loaded -- so a run asking
// for Bold in an app that registered no bold font renders regular rather than
// failing. Registering the variant is what turns it on.
struct TextSpan {
  std::string text;
  Color color;
  colors::FontWeight weight = colors::FontWeight::Regular;
};

inline bool operator==(const TextSpan &a, const TextSpan &b) {
  return a.text == b.text && a.color.r == b.color.r &&
         a.color.g == b.color.g && a.color.b == b.color.b &&
         a.color.a == b.color.a && a.weight == b.weight;
}

struct HasThemeSnapshot : BaseComponent {
  Theme theme;
};

struct HasCheckboxMark : BaseComponent {};

struct HasLabel : BaseComponent {
  TextAlignment alignment = TextAlignment::None;
  TextOverflow text_overflow = TextOverflow::Clip;
  bool truncated = false;
  float letter_spacing = 0.f; // Additional spacing between characters (pixels)
  // Per-side space between this label and its box; unset means Theme's value.
  std::optional<Vector2Type> text_inset;
  // Row height the lines stack at, from with_line_height. Unset means the
  // face's measured line height, which need not equal the font pixel size.
  std::optional<Size> line_height;

  std::string label;
  // When non-empty, the label is drawn as a sequence of colored runs (each with
  // its own color) instead of the single `label` string. `label` still holds the
  // concatenated text so layout/measurement/overflow work unchanged.
  std::vector<TextSpan> spans;
  bool is_disabled = false;

  // For auto-contrast text color calculation
  // When set, the renderer will use colors::auto_text_color() to pick
  // the best text color for readability against this background.
  std::optional<Color> background_hint;

  // Explicit text color override (set via with_text_color())
  // When set, this color is used instead of theme font color or auto-contrast.
  std::optional<Color> explicit_text_color;

  // Text stroke/outline configuration
  // When set, renders text outline behind the main text for better visibility
  std::optional<TextStroke> text_stroke;

  // Text drop shadow configuration
  // When set, renders a shadow behind the text for depth/legibility
  std::optional<TextShadow> text_shadow;

  // Horizontal offset applied to the label rect before text rendering.
  // Positive values push text rightward (used by text_input for padding inset).
  float text_x_offset = 0.f;

  // Vertical offset applied after centering to compensate for font descent.
  // Positive values push text downward (useful for visual centering when
  // measure_text includes descent in its height but visible glyphs don't
  // extend below the baseline).
  float text_y_offset = 0.f;

  HasLabel(const std::string &str, bool is_disabled_ = false)
      : label(str), is_disabled(is_disabled_) {}
  HasLabel() : label(""), is_disabled(false) {}

  auto &set_alignment(TextAlignment align_) {
    alignment = align_;
    return *this;
  }

  auto &set_text_overflow(TextOverflow overflow) {
    text_overflow = overflow;
    return *this;
  }

  auto &set_letter_spacing(float spacing) {
    letter_spacing = spacing;
    return *this;
  }

  auto &set_text_inset(const std::optional<Vector2Type> &inset) {
    text_inset = inset;
    return *this;
  }

  auto &set_line_height(const std::optional<Size> &height) {
    line_height = height;
    return *this;
  }

  auto &set_label(const std::string &str) {
    label = str;
    return *this;
  }

  auto &set_spans(const std::vector<TextSpan> &s) {
    spans = s;
    return *this;
  }

  auto &set_disabled(bool dis_) {
    is_disabled = dis_;
    return *this;
  }

  auto &set_background_hint(Color bg) {
    background_hint = bg;
    return *this;
  }

  auto &clear_background_hint() {
    background_hint = std::nullopt;
    return *this;
  }

  auto &set_explicit_text_color(Color color) {
    explicit_text_color = color;
    return *this;
  }

  auto &clear_explicit_text_color() {
    explicit_text_color = std::nullopt;
    return *this;
  }

  auto &set_text_stroke(const TextStroke &stroke) {
    text_stroke = stroke;
    return *this;
  }

  auto &set_text_stroke(Color color, float thickness = 2.0f) {
    text_stroke = TextStroke{color, thickness};
    return *this;
  }

  auto &clear_text_stroke() {
    text_stroke = std::nullopt;
    return *this;
  }

  bool has_text_stroke() const {
    return text_stroke.has_value() && text_stroke->has_stroke();
  }

  auto &set_text_shadow(const TextShadow &shadow) {
    text_shadow = shadow;
    return *this;
  }

  auto &set_text_shadow(Color color, float offset_x = 2.0f,
                        float offset_y = 2.0f) {
    text_shadow = TextShadow{color, offset_x, offset_y};
    return *this;
  }

  auto &clear_text_shadow() {
    text_shadow = std::nullopt;
    return *this;
  }

  bool has_text_shadow() const {
    return text_shadow.has_value() && text_shadow->has_shadow();
  }
};

struct IsDisabled : BaseComponent {};

inline bool is_disabled(const Entity &e) {
  return e.has<IsDisabled>() || (e.has<HasLabel>() && e.get<HasLabel>().is_disabled);
}

inline bool
is_dimension_percent_based(const UIComponent::AxisArray<Size, 6> &desire,
                           Axis axis) {
  bool is_pct_dim = false;
  switch (axis) {
  case Axis::X:
    is_pct_dim = desire[Axis::left].dim == Dim::Percent ||
                 desire[Axis::right].dim == Dim::Percent;
    break;
  case Axis::Y:
    is_pct_dim = desire[Axis::top].dim == Dim::Percent ||
                 desire[Axis::bottom].dim == Dim::Percent;
    break;
  case Axis::top:
  case Axis::bottom:
  case Axis::right:
  case Axis::left:
    is_pct_dim = desire[axis].dim == Dim::Percent;
    break;
  }
  return is_pct_dim;
}

} // namespace ui

} // namespace afterhours

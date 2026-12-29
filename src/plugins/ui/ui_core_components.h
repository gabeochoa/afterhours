#pragma once

#include <filesystem>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "text_advance.h"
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

// A layout violation the most recent layout pass actually detected, kept on
// the child it belongs to so the renderer doesn't need a second detector.
//
// These are the same two detections that produce the "Layout wrap" and
// "Layout overflow" warnings, recorded at the place each warning is raised
// and before warn_once decides whether anyone needs to hear about it again.
// That ordering matters: the memo exists to stop the log flooding, and if the
// stripe read it too, a violation would paint on its first frame and then
// vanish while the layout was still wrong.
//
// The amounts say how far the child's margin box runs past the parent's
// content box on each axis, in the parent's content space. Zero on an axis
// means that axis fits. A clean pass clears the whole record, so fixing the
// layout takes the stripe away on the next frame without anyone invalidating
// anything.
struct LayoutViolation {
  // A NoWrap row or column ran out of room before this child, or the child
  // asked for debug_wrap and would have wrapped. The child may still land
  // inside the parent, because a wrap that was allowed to happen put it on
  // the next line, so this can be set with both amounts at zero.
  bool wrap = false;
  // The child ended up outside the parent once it had been placed.
  bool overflow = false;
  float past_right = 0.f;
  float past_bottom = 0.f;

  [[nodiscard]] bool any() const { return wrap || overflow; }
};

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
  AxisArray<Size> desired;
  AxisArray<Size>
      min_size; // Minimum size constraint (Dim::None = no constraint)
  AxisArray<Size>
      max_size; // Maximum size constraint (Dim::None = no constraint)
  AxisArray<Size, 6> desired_padding;
  AxisArray<Size, 6> desired_margin;

  int render_layer = 0;
  // Where this element sits among its siblings, from ComponentConfig's
  // with_order(). Autolayout stable-sorts each child list by it before
  // anything measures, so one number moves layout, paint, hit-testing and
  // tab order together instead of letting them disagree.
  int order = 0;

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
  // What the last layout pass found wrong with this component's place in its
  // parent. Always recorded, because layout has already done the arithmetic
  // by the time it gets here; Theme::show_layout_violations decides whether
  // anyone paints it.
  LayoutViolation layout_violation;
  float gap = 0.f;                // Spacing between children (resolved pixels)
  Size desired_gap = pixels(0.f); // Spacing between children (unresolved)

  bool should_hide = false;
  bool was_rendered_to_screen = false;
  bool absolute = false;
  // Absolute children of a control anchor to its box, not its content area.
  // A button's padding insets flow content and sizes the label; it was never
  // a coordinate origin, and treating it as one put an arrow declared at
  // (12, 10) one default padding below the label. Plain containers keep the
  // content box that trailing_anchor_test pins.
  bool absolute_children_use_box = false;
  bool skip_grid_snap = false;
  bool skip_when_tabbing = false;
  std::optional<float> focus_ring_offset;
  std::optional<float> focus_ring_thickness;
  std::optional<bool> focus_ring_dotted;
  std::optional<FocusRingStyle> focus_ring_style;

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

  auto &set_desired_width(Size s) {
    desired[Axis::X] = s;
    return *this;
  }

  auto &set_desired_height(Size s) {
    desired[Axis::Y] = s;
    return *this;
  }

  auto &set_min_width(Size s) {
    min_size[Axis::X] = s;
    return *this;
  }

  auto &set_max_width(Size s) {
    max_size[Axis::X] = s;
    return *this;
  }

  auto &set_min_height(Size s) {
    min_size[Axis::Y] = s;
    return *this;
  }

  auto &set_max_height(Size s) {
    max_size[Axis::Y] = s;
    return *this;
  }

  auto &set_desired_margin(Size s, Axis axis) {
    if (axis == Axis::X) {
      desired_margin[Axis::left] = s;
      desired_margin[Axis::right] = s;
      return *this;
    }
    if (axis == Axis::Y) {
      desired_margin[Axis::top] = s;
      desired_margin[Axis::bottom] = s;
      return *this;
    }
    desired_margin[axis] = s;
    return *this;
  }

  auto &set_desired_margin(Margin margin) {
    desired_margin[Axis::top] = margin.top;
    desired_margin[Axis::left] = margin.left;
    desired_margin[Axis::bottom] = margin.bottom;
    desired_margin[Axis::right] = margin.right;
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
      desired_padding[Axis::left] = s;
      desired_padding[Axis::right] = s;
      return *this;
    }
    if (axis == Axis::Y) {
      desired_padding[Axis::top] = s;
      desired_padding[Axis::bottom] = s;
      return *this;
    }
    desired_padding[axis] = s;
    return *this;
  }

  auto &set_desired_padding(Padding padding) {
    padding_is_default = false;
    desired_padding[Axis::top] = padding.top;
    desired_padding[Axis::left] = padding.left;
    desired_padding[Axis::bottom] = padding.bottom;
    desired_padding[Axis::right] = padding.right;
    return *this;
  }

  auto &set_flex_direction(FlexDirection flex) {
    flex_direction = flex;
    return *this;
  }

  auto &set_justify_content(JustifyContent jc) {
    justify_content = jc;
    return *this;
  }

  auto &set_align_items(AlignItems ai) {
    align_items = ai;
    return *this;
  }

  auto &set_self_align(SelfAlign sa) {
    self_align = sa;
    return *this;
  }

  auto &set_flex_wrap(FlexWrap fw) {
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
    // A new pass starts from "nothing is wrong". Carrying last frame's
    // record forward would leave a stripe on a layout the caller just fixed,
    // and on a child that has moved to a different parent entirely.
    layout_violation = {};
  }
};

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
    generated_family_aliases.erase(font_name);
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

  // -- Families -----------------------------------------------------------
  //
  // A family the manager knows about, rather than a naming convention the
  // app has to plan, ladder and register itself (hanabi #659). Asking a
  // mono face for semibold used to draw regular, because there was no
  // semibold mono file and the fallback was the base rather than the bold
  // that did exist; a quote that should lean needed the italics registered
  // as a family of their own so bold inside it did not fall upright
  // mid-sentence.
  struct FontFace {
    int weight = 400;
    bool italic = false;
    std::string path;
  };
  struct ResolvedFace {
    std::string family;
    std::string name; // registered font name to draw with
    std::string path;
    int requested_weight = 400;
    int weight = 400;
    bool requested_italic = false;
    bool italic = false;
    [[nodiscard]] bool exact() const {
      return weight == requested_weight && italic == requested_italic;
    }
  };

  // Load every face and alias the old spellings onto the nearest real one,
  // so "<family>", "<family>@bold" and friends keep working for code that
  // names them directly. False when no face loaded; a face whose file is
  // missing is skipped and named in the log rather than registered as a
  // hole a later lookup falls into.
  bool register_family(const std::string &family,
                       const std::vector<FontFace> &faces) {
    bool any = false;
    for (const FontFace &face : faces) {
      if (face.path.empty())
        continue;
      // Existence, not is_font_loaded: the recording backends answer
      // false for every face, and a family still has to resolve there.
      if (!std::filesystem::exists(face.path)) {
        log_warn("font family '{}': no face at '{}' ({} {}), skipping it",
                 family, face.path, face.weight,
                 face.italic ? "italic" : "upright");
        continue;
      }
      add_family_face(family, face, load_font_from_file(face.path.c_str()));
      any = true;
    }
    if (any)
      alias_family(family);
    return any;
  }
  // One face the caller already loaded: a bundled face, a system face, a
  // test's. Same aliasing.
  void register_family_font(const std::string &family, int weight,
                            bool italic, Font font) {
    add_family_face(family, FontFace{weight, italic, ""}, font);
    alias_family(family);
  }
  [[nodiscard]] bool has_family(const std::string &family) const {
    return families.contains(family);
  }
  [[nodiscard]] std::vector<FontFace> family_faces(const std::string &f) const {
    std::vector<FontFace> out;
    if (auto it = families.find(f); it != families.end())
      for (const auto &face : it->second)
        out.push_back(FontFace{face.weight, face.italic, face.path});
    return out;
  }

  // Which face a request actually gets, so a settings screen can report a
  // fallback instead of inferring one from a missing alias. Slant first:
  // an italic request takes an italic face at the wrong weight before an
  // upright one at the right weight, because leaning is the point. Weight
  // then follows the CSS rule rather than plain distance -- above 500 the
  // nearest heavier face wins (semibold mono gets the bold), below 400 the
  // nearest lighter, and 400/500 look at each other first.
  [[nodiscard]] std::optional<ResolvedFace>
  resolved_face(const std::string &family, int weight, bool italic) const {
    const std::string name = family_of(family);
    const auto it = families.find(name);
    if (it == families.end() || it->second.empty())
      return std::nullopt;
    const FamilyFace *best = nullptr;
    for (bool slant : {italic, !italic}) {
      std::vector<const FamilyFace *> faces;
      for (const auto &face : it->second)
        if (face.italic == slant)
          faces.push_back(&face);
      if (faces.empty())
        continue;
      std::sort(faces.begin(), faces.end(), [](const FamilyFace *a,
                                                const FamilyFace *b) {
        return a->weight < b->weight;
      });
      const auto at = [&](int w) -> const FamilyFace * {
        for (const FamilyFace *f : faces)
          if (f->weight == w)
            return f;
        return nullptr;
      };
      const auto heavier = [&](int w) -> const FamilyFace * {
        for (const FamilyFace *f : faces)
          if (f->weight > w)
            return f;
        return nullptr;
      };
      const auto lighter = [&](int w) -> const FamilyFace * {
        const FamilyFace *out = nullptr;
        for (const FamilyFace *f : faces)
          if (f->weight < w)
            out = f;
        return out;
      };
      best = at(weight);
      if (!best && weight == 400)
        best = at(500);
      if (!best && weight == 500)
        best = at(400);
      if (!best)
        best = weight > 500 || weight == 500
                   ? (heavier(weight) ? heavier(weight) : lighter(weight))
                   : (lighter(weight) ? lighter(weight) : heavier(weight));
      if (best)
        break;
    }
    if (!best)
      return std::nullopt;
    return ResolvedFace{name,    best->name, best->path, weight,
                        best->weight, italic, best->italic};
  }
  [[nodiscard]] std::optional<ResolvedFace>
  resolved_face(const std::string &family, colors::FontWeight weight,
                bool italic = false) const {
    return resolved_face(family, static_cast<int>(weight), italic);
  }
  // The face behind a registered name, when a family owns it. This is how a
  // renderer holding only the active font name knows what weight and slant
  // the component asked for.
  [[nodiscard]] std::optional<ResolvedFace>
  face_named(const std::string &font_name) const {
    for (const auto &[family, faces] : families)
      for (const auto &face : faces)
        if (face.name == font_name)
          return ResolvedFace{family, face.name, face.path, face.weight,
                              face.weight, face.italic, face.italic};
    return std::nullopt;
  }

  // Resolve a (base, weight) to a font name. A registered family answers
  // with its nearest real face; anything else keeps the old convention,
  // "<base>@<weight>" falling back to the base with a warning, because an
  // app that never registered a family should still hear about a bold it
  // does not have.
  std::string resolve_weighted(const std::string &base,
                               colors::FontWeight w) const {
    if (const auto face = resolved_face(base, w, false))
      return face->name;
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

private:
  struct FamilyFace {
    int weight = 400;
    bool italic = false;
    std::string path;
    std::string name;
  };
  std::map<std::string, std::vector<FamilyFace>> families;
  std::set<std::string> generated_family_aliases;

  // A family name, or a face or alias one of its faces is registered under.
  std::string family_of(const std::string &name) const {
    if (families.contains(name))
      return name;
    for (const auto &[family, faces] : families) {
      for (const auto &face : faces)
        if (face.name == name)
          return family;
      for (colors::FontWeight w :
           {colors::FontWeight::Light, colors::FontWeight::Medium,
            colors::FontWeight::SemiBold, colors::FontWeight::Bold})
        if (name == family + weight_suffix(w))
          return family;
    }
    return name;
  }
  void add_family_face(const std::string &family, const FontFace &face,
                       Font font) {
    const std::string name = family + "@" + std::to_string(face.weight) +
                             (face.italic ? "i" : "");
    auto &faces = families[family];
    std::erase_if(faces, [&](const FamilyFace &f) {
      return f.weight == face.weight && f.italic == face.italic;
    });
    faces.push_back(FamilyFace{face.weight, face.italic, face.path, name});
    load_font(name, font);
  }
  void alias_family(const std::string &family) {
    for (colors::FontWeight w :
         {colors::FontWeight::Light, colors::FontWeight::Regular,
          colors::FontWeight::Medium, colors::FontWeight::SemiBold,
          colors::FontWeight::Bold})
      if (const auto face = resolved_face(family, w, false)) {
        const std::string alias = family + weight_suffix(w);
        // Incremental registration must not replace an explicit face the
        // caller hasn't read yet: registering 600 used to turn @bold into
        // semibold, so the next lookup registered semibold as 700.
        if (!fonts.contains(alias) || generated_family_aliases.contains(alias)) {
          fonts[alias] = fonts.at(face->name);
          generated_family_aliases.insert(alias);
        }
      }
    measure_memo::invalidate();
    if (auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>())
      cache->clear();
  }

public:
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
// A thing that isn't text, sitting in a line of it: an icon, a keycap, a
// spinning watermelon. Layout only ever needs a box, so that's all this
// carries -- the registry in inline_objects.h knows how to paint the key.
// Width is in ems because the same label renders at several sizes, and the
// height is the line's, the way emoji behave.
struct InlineObject {
  std::string key; // "model:watermelon", "icon:coin"
  float width_em = 1.f;
  std::string alt; // what screen readers and dumps get instead
  bool operator==(const InlineObject &) const = default;
};

// U+FFFC OBJECT REPLACEMENT CHARACTER, which is exactly what it's for. It
// keeps byte offsets, grapheme splitting and selection honest without a
// parallel index space.
inline constexpr const char *kInlineObjectText = "\xEF\xBF\xBC";

// Where a run sits against the line's baseline. A script run is real
// smaller text, not a full-size glyph nudged up: measurement, wrapping and
// ellipsis all ask for its width at the size it draws at, so H2O takes the
// room H2O takes.
enum struct TextBaseline {
  Normal,
  Superscript,
  Subscript,
};

inline constexpr float TEXT_SCRIPT_SCALE = 0.7f;

struct TextSpan {
  std::string text;
  Color color;
  colors::FontWeight weight = colors::FontWeight::Regular;
  std::optional<InlineObject> object = std::nullopt;
  // A family (or plain font) of its own, so inline code can take the mono
  // face in the middle of a sentence, and a slant, so emphasis can lean.
  // Empty face means the label's; italic resolves inside whichever family
  // that is, so bold italic is a face rather than a second family.
  std::string face = "";
  bool italic = false;
  // Painted rules, so a link doesn't need the caller to re-derive the
  // rectangle the label already knew, and a struck price stays one span.
  // Both may be set. The rule covers the run's advance on its laid-out
  // line, spaces the caller put inside the run included; an inline object
  // is a box rather than text, so it takes neither.
  bool underline = false;
  bool strikethrough = false;
  // Unset means the run's own colour. A separate colour is what lets a
  // link keep readable text over an accent rule.
  std::optional<Color> decoration_color = std::nullopt;
  // A highlight behind this run, and only this run. The band covers the
  // run's laid-out advance the way a rule does -- spaces inside the run
  // included, but not the plain text beside it -- and its measured text
  // extent vertically, so a script's highlight follows the script.
  // Wrapping gives each line its own band, and the dots of a cut run stay
  // highlighted because they joined that run. An inline object takes none.
  std::optional<Color> background_color = std::nullopt;
  TextBaseline baseline = TextBaseline::Normal;
  // Arbitrary size and shift, for the mixed line a fixed script can't
  // express: a drop cap, a price whose cents sit small and high, a footnote
  // marker at the size the design actually asked for.
  //
  // `size_scale` is a multiple of the label's resolved size rather than
  // pixels, because the label's size already went through ui_scale, text
  // scale and the screen, and a run pinned in pixels would stop following
  // all three. It replaces the script scale instead of multiplying it, so
  // a superscript at 0.5 is half the label and not half of 0.7.
  // `baseline_shift_em` is in label ems, positive down the way y runs, so
  // -0.3 raises a run by a little under a third of the label's size. Each
  // overrides its half of the baseline default on its own: a big run with
  // no shift sits on the line's baseline, and a shifted run with no scale
  // keeps the size its baseline gave it.
  //
  // A scale that isn't a positive finite number, and a shift that isn't
  // finite, count as unset. An inline object is a box, so it takes neither.
  std::optional<float> size_scale = std::nullopt;
  std::optional<float> baseline_shift_em = std::nullopt;

  [[nodiscard]] bool decorated() const {
    return underline || strikethrough;
  }
};

inline bool operator==(const TextSpan &a, const TextSpan &b) {
  const auto same_color = [](Color x, Color y) {
    return x.r == y.r && x.g == y.g && x.b == y.b && x.a == y.a;
  };
  const auto same_optional_color = [&](const std::optional<Color> &x,
                                       const std::optional<Color> &y) {
    return x.has_value() == y.has_value() && (!x || same_color(*x, *y));
  };
  return a.text == b.text && same_color(a.color, b.color) &&
         a.weight == b.weight && a.object == b.object &&
         a.underline == b.underline && a.strikethrough == b.strikethrough &&
         a.baseline == b.baseline &&
         same_optional_color(a.decoration_color, b.decoration_color) &&
         same_optional_color(a.background_color, b.background_color) &&
         a.size_scale == b.size_scale &&
         a.baseline_shift_em == b.baseline_shift_em &&
         a.face == b.face && a.italic == b.italic;
}

// What a run actually draws at, once its own fields have had their say over
// the script defaults. Everything that measures, wraps, cuts, sizes a box
// or paints reads these two, so a run can't be one size to the layout and
// another to the renderer.
inline float text_span_size_scale(const TextSpan &span) {
  if (span.object)
    return 1.f;
  if (span.size_scale && std::isfinite(*span.size_scale) &&
      *span.size_scale > 0.f)
    return *span.size_scale;
  return span.baseline == TextBaseline::Normal ? 1.f : TEXT_SCRIPT_SCALE;
}

inline float text_span_baseline_shift_em(const TextSpan &span) {
  if (span.object)
    return 0.f;
  if (span.baseline_shift_em && std::isfinite(*span.baseline_shift_em))
    return *span.baseline_shift_em;
  // The script shifts, which keep digits and capitals inside the
  // nominal line. A caller who wants more says so.
  switch (span.baseline) {
  case TextBaseline::Superscript:
    return -0.30f;
  case TextBaseline::Subscript:
    return 0.16f;
  case TextBaseline::Normal:
    break;
  }
  return 0.f;
}

inline float text_span_font_size(const TextSpan &span, float font_size) {
  return font_size * text_span_size_scale(span);
}

// Ordinary text at the label's size, on the label's baseline. Such a run
// keeps the call shapes it always had, in layout and in both renderers.
inline bool text_span_sits_on_line(const TextSpan &span) {
  return text_span_size_scale(span) == 1.f &&
         text_span_baseline_shift_em(span) == 0.f;
}

// The font one run draws in. A run with no face, no weight and no slant is
// the label's own, exactly as before spans could say more; a run that names
// a family resolves inside it, and a slant resolves inside whichever family
// it is in rather than falling upright at a weight boundary.
inline std::string font_name_for_span(const FontManager &fm,
                                      const std::string &base,
                                      const TextSpan &span,
                                      colors::FontWeight inherited_weight =
                                          colors::FontWeight::Regular,
                                      bool inherited_italic = false) {
  if (span.face.empty() && span.weight == colors::FontWeight::Regular &&
      !span.italic && inherited_weight == colors::FontWeight::Regular &&
      !inherited_italic)
    return base;
  const std::string family = span.face.empty() ? base : span.face;
  const colors::FontWeight weight =
      span.face.empty() && span.weight == colors::FontWeight::Regular
          ? inherited_weight
          : span.weight;
  const bool italic = span.italic || (span.face.empty() && inherited_italic);
  if (const auto face = fm.resolved_face(family, weight, italic))
    return face->name;
  return fm.resolve_weighted(family, weight);
}

struct HasThemeSnapshot : BaseComponent {
  Theme theme;
};

// A drawn check: how heavy its strokes are, and how much of its path is
// drawn by arc length. Progress is 1 unless a widget-motion track is
// drawing the mark in or out, which keeps the renderer free of animation
// types; the style defaults are the strokes both renderers always drew.
struct HasCheckboxMark : BaseComponent {
  float size_fraction = 0.5f;
  std::optional<float> thickness;
  std::optional<Color> color;
  float progress = 1.f;
};

struct HasLabel : BaseComponent {
  TextAlignment alignment = TextAlignment::None;
  TextOverflow text_overflow = TextOverflow::Clip;
  bool truncated = false;
  float measured_text_width = 0.f;
  float measured_font_size = 0.f;
  Vector2Type measured_text_inset{0.f, 0.f};
  float letter_spacing = 0.f; // Additional spacing between characters (pixels)
  // Em tracking and tabular digits (text_advance.h). Unset/false keeps
  // the historical advance exactly.
  TextAdvance advance;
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
  // The colour this label takes when disabled, stated by the caller. The
  // state and its paint are separate: a design system with filed disabled
  // opacities has already applied them, and darkening again is what made
  // apps stop telling the library the control was disabled at all.
  std::optional<Color> disabled_text_color;

  // Text stroke/outline configuration
  // When set, renders text outline behind the main text for better visibility
  std::optional<TextStroke> text_stroke;

  // Text drop shadow configuration
  // When set, renders a shadow behind the text for depth/legibility
  std::optional<TextShadow> text_shadow;

  // Display-type effects: squeeze, blurred shadow, gradient fill and
  // chromatic fringing. The squeeze is measurement, so layout reads this
  // too; the rest is paint.
  TextEffects text_effects;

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

  auto &set_advance(const TextAdvance &value) {
    advance = value;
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

  auto &set_text_effects(const TextEffects &effects) {
    text_effects = effects;
    return *this;
  }

  // The effects to draw with. A shadow set the older way still counts, so
  // with_text_shadow() and a squeeze compose; a shadow inside the effects
  // wins when a caller set both, because it's the more specific config.
  TextEffects effects() const {
    TextEffects out = text_effects;
    if (!out.shadow.has_value())
      out.shadow = text_shadow;
    return out;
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

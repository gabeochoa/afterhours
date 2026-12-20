#pragma once

#include "../../config.h"
#include "../color.h"
#include "imm_components.h"
#include "menu.h"
#include "text_input/text_input.h"

#include <array>
#include <optional>
#include <span>
#include <string>

namespace afterhours::ui {
struct HasColorSwatchState : BaseComponent {
  std::string hex_text;
  EntityID hex_id = -1;
  bool press_began_while_open = false;
  // The preset under the pointer while a preset panel is built. The
  // anchor shows it instead of the saved value, and callers can read it
  // to preview elsewhere. Preview only: the caller's value changes when
  // a preset is clicked (published), never on hover.
  std::optional<Color> hover_preview;
  // The popover editor's working colour. Drag and key callbacks run
  // after the build, so they land here and the next build publishes
  // the edit to the caller's value, the same shape as slider state.
  Color editor_value{0, 0, 0, 255};
  Color editor_before{0, 0, 0, 255};
  bool editor_changed = false;
  bool editor_tracking = false;
  EntityID editor_square_id = -1;
};

// The palette the preset grid ships with when the caller has no opinion.
// Callers pass their own span to the widget; a brand colour is then one
// more entry in the app's list, never a library edit.
inline std::span<const Color> default_color_presets() {
  static constexpr std::array<Color, 24> presets = {{
      colors::hex(0x3C659C), colors::hex(0x2E7D6B), colors::hex(0x4C9141),
      colors::hex(0xB8860B), colors::hex(0xC25E3A), colors::hex(0xB03A48),
      colors::hex(0x9B4D8F), colors::hex(0x5E4FA3), colors::hex(0x2F5D8A),
      colors::hex(0x256B5E), colors::hex(0x3E7031), colors::hex(0x8A6914),
      colors::hex(0x96422A), colors::hex(0x8A2F3A), colors::hex(0x773A6D),
      colors::hex(0x463A7D), colors::hex(0x6B7D94), colors::hex(0x5F7267),
      colors::hex(0x767A4A), colors::hex(0x8A7A52), colors::hex(0x84635A),
      colors::hex(0x7A5A64), colors::hex(0x655A78), colors::hex(0x4A4F5E),
  }};
  return presets;
}
} // namespace afterhours::ui

namespace afterhours::ui::imm {

namespace color_swatch_detail {
float row_height(UIContextCore &ctx, const ComponentConfig &config);

inline float row_height(HasUIContext auto &ctx, const ComponentConfig &config) {
  return row_height(ctx.core(), config);
}

float button_pad(UIContextCore &ctx, Axis axis);

inline float button_pad(HasUIContext auto &ctx, Axis axis) {
  return button_pad(ctx.core(), axis);
}

inline void draw_checker(RectangleType r, Color dark, Color light) {
  const float cell = std::max(2.f, r.height / 5.f);
  afterhours::draw_rectangle(r, dark);
  for (float y = r.y; y < r.y + r.height; y += cell) {
    const int row = static_cast<int>((y - r.y) / cell);
    for (float x = r.x + (row % 2 ? cell : 0.f); x < r.x + r.width;
         x += cell * 2.f) {
      const float w = std::min(cell, r.x + r.width - x);
      const float h = std::min(cell, r.y + r.height - y);
      afterhours::draw_rectangle(RectangleType{x, y, w, h}, light);
    }
  }
}

bool channel_row(UIContextCore &ctx, EntityParent row_pair,
                 const std::string &name, const std::string &letter,
                 const std::string &readout, float &channel01,
                 const ComponentConfig &config, float item_h);

bool channel_row(HasUIContext auto &ctx, EntityParent row_pair,
                 const std::string &name, const std::string &letter,
                 const std::string &readout, float &channel01,
                 const ComponentConfig &config, float item_h) {
  return channel_row(ctx.core(), row_pair, name, letter, readout, channel01,
                     config, item_h);
}


// The hex field is a text_input, and text editing still resolves its own
// action names in the typed path, where a missing enumerator falls back
// to a default chord. So the compiled panels take it the way they take
// input: one function pointer the shell fills in for the call, rather
// than a second copy of every panel per host enum or a text core pulled
// into this change.
struct HexField {
  void *context = nullptr;
  bool (*build_fn)(void *, EntityParent, HasColorSwatchState &, Color &,
                   const ComponentConfig &, float) = nullptr;

  bool build(EntityParent row_pair, HasColorSwatchState &state, Color &value,
             const ComponentConfig &config, float item_h) const {
    return build_fn && build_fn(context, row_pair, state, value, config, item_h);
  }
};

bool hex_field(HasUIContext auto &ctx, EntityParent row_pair,
               HasColorSwatchState &state, Color &value,
               const ComponentConfig &config, float item_h) {
  if (ctx.focus_id != state.hex_id)
    state.hex_text = colors::to_hex_string(value);

  auto row = div(ctx, row_pair,
                 ComponentConfig::inherit_from(config, "color_hex_row")
                     .with_size(ComponentSize{percent(1.f), pixels(item_h)})
                     .with_flex_direction(FlexDirection::Row)
                     .with_align_items(AlignItems::Center)
                     .with_transparent_bg()
                     .without_border());
  div(ctx, mk(row.ent(), 0),
      ComponentConfig::inherit_from(config, "color_hex_hash")
          .with_size(ComponentSize{pixels(20.f), pixels(item_h)})
          .with_label("#")
          .with_transparent_bg()
          .without_border()
          .with_skip_tabbing(true));
  auto field = text_input(
      ctx, mk(row.ent(), 1), state.hex_text,
      ComponentConfig::inherit_from(config, "color_hex_field")
          .with_size(ComponentSize{expand(), pixels(item_h)}));
  state.hex_id = field.id();
  if (!field)
    return false;
  const auto parsed = colors::parse_hex(state.hex_text);
  if (!parsed.has_value() || (parsed->r == value.r && parsed->g == value.g &&
                              parsed->b == value.b && parsed->a == value.a))
    return false;
  value = *parsed;
  return true;
}

template <typename Ctx> HexField hex_field_for(Ctx &ctx) {
  return {&ctx, [](void *context, EntityParent row_pair,
                   HasColorSwatchState &state, Color &value,
                   const ComponentConfig &config, float item_h) {
            return hex_field(*static_cast<Ctx *>(context), row_pair, state,
                             value, config, item_h);
          }};
}

inline bool same_color(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// Whether this frame's anchor click should toggle a swatch popover.
// The press half of a closing click is the popover's outside-press
// dismissal. Without remembering which side of it we were on, the
// release half lands as a fresh toggle and the anchor can never close
// its own panel. Latch, never overwrite: a press edge can stay raised
// into the frame after dismissal already set open false, and
// re-recording then would clear the memory this guard exists to keep.
bool popover_toggle(UIContextCore &ctx, HasColorSwatchState &state,
                    const RectangleType &anchor, bool clicked, bool open,
                    bool disabled);

inline bool popover_toggle(HasUIContext auto &ctx, HasColorSwatchState &state,
                           const RectangleType &anchor, bool clicked, bool open,
                           bool disabled) {
  return popover_toggle(ctx.core(), state, anchor, clicked, open, disabled);
}

inline void draw_sv_square(RectangleType r, float hue) {
  const Color pure = colors::from_hsv(colors::HSV{hue, 1.f, 1.f});
  const Color white{255, 255, 255, 255};
  // Saturation first, then value as a black overlay. One four-corner
  // gradient triangulates the quad and leaves a diagonal seam.
  afterhours::draw_rectangle_gradient_h(r, white, pure);
  afterhours::draw_rectangle_gradient_v(r, Color{0, 0, 0, 0},
                                        Color{0, 0, 0, 255});
}

inline void draw_hue_strip(RectangleType r) {
  const float seg_w = r.width / 6.f;
  for (int i = 0; i < 6; i++) {
    const float x = r.x + seg_w * static_cast<float>(i);
    const float w = std::min(seg_w + 1.f, r.x + r.width - x);
    if (w <= 0.f)
      break;
    const Color left =
        colors::from_hsv(colors::HSV{static_cast<float>(i * 60), 1.f, 1.f});
    const Color right = colors::from_hsv(
        colors::HSV{static_cast<float>((i + 1) * 60), 1.f, 1.f});
    afterhours::draw_rectangle_gradient_h(RectangleType{x, r.y, w, r.height},
                                          left, right);
  }
}

inline void draw_alpha_strip(RectangleType r, Color base, Color dark,
                             Color light) {
  draw_checker(r, dark, light);
  afterhours::draw_rectangle_gradient_h(
      r, Color{base.r, base.g, base.b, 0},
      Color{base.r, base.g, base.b, 255});
}

inline void draw_editor_handle(Vector2Type center, float radius, Color fill,
                               Color light, Color dark) {
  afterhours::draw_circle_v(center, radius, dark);
  afterhours::draw_circle_v(center, std::max(1.f, radius - 1.f), light);
  afterhours::draw_circle_v(center, std::max(1.f, radius - 3.f), fill);
}

// One source for the preset panel's numbers, so the popover can size
// itself from the same layout the chips are built with.
inline constexpr int kPresetColumns = 8;

struct PresetLayout {
  int columns, rows;
  float chip_w, chip_h, gap, pad, width, height;
};

inline PresetLayout preset_layout(float item_h, size_t preset_count) {
  PresetLayout l;
  l.columns =
      std::min<int>(kPresetColumns, std::max<int>(static_cast<int>(preset_count), 1));
  l.rows = preset_count == 0
               ? 0
               : (static_cast<int>(preset_count) + l.columns - 1) / l.columns;
  l.chip_w = item_h * 0.82f;
  l.chip_h = item_h * 0.72f;
  l.gap = std::max(2.f, item_h * 0.16f);
  l.pad = std::max(4.f, item_h * 0.33f);
  l.width = 2 * l.pad + l.columns * l.chip_w + (l.columns - 1) * l.gap;
  l.height =
      2 * l.pad + l.rows * l.chip_h + item_h + l.rows * l.gap;
  return l;
}

bool preset_panel(UIContextCore &ctx, HexField hex, EntityParent body_pair,
                  HasColorSwatchState &state, Color &value,
                  std::span<const Color> presets, const PresetLayout &layout,
                  const ComponentConfig &config, float item_h, bool full_width,
                  bool &picked);

inline bool preset_panel(HasUIContext auto &ctx, EntityParent body_pair,
                         HasColorSwatchState &state, Color &value,
                         std::span<const Color> presets,
                         const PresetLayout &layout,
                         const ComponentConfig &config, float item_h,
                         bool full_width, bool &picked) {
  return preset_panel(ctx.core(), hex_field_for(ctx), body_pair, state, value,
                      presets, layout, config, item_h, full_width, picked);
}
struct EditorLayout {
  float pad, gap, width, height, square_h, strip_h;
};

inline EditorLayout editor_layout(float item_h) {
  EditorLayout l;
  l.pad = std::max(4.f, item_h * 0.33f);
  l.gap = std::max(2.f, item_h * 0.16f);
  l.width = item_h * 8.33f;
  l.square_h = (l.width - 2.f * l.pad) * 0.48f;
  l.strip_h = std::max(8.f, item_h * 0.33f);
  l.height = 2.f * l.pad + l.square_h + 2.f * l.strip_h + 2.f * item_h +
             4.f * l.gap;
  return l;
}

inline HasColorSwatchState *editor_state(EntityID id) {
  auto ent = UICollectionHolder::getEntityForID(id);
  if (!ent.valid() || !ent.asE().template has<HasColorSwatchState>())
    return nullptr;
  return &ent.asE().template get<HasColorSwatchState>();
}

inline void set_editor_pending(HasColorSwatchState &state, Color next) {
  if (same_color(next, state.editor_value))
    return;
  state.editor_value = next;
  state.editor_changed = true;
}

enum struct EditorSurface { SV, Hue, Alpha };

void apply_editor_pos(HasColorSwatchState &state, EditorSurface kind, float nx,
                      float ny);

void attach_editor_surface(Entity &ent, EntityID state_id, EditorSurface kind);

// Up and down have no listener twin to HasLeftRightListener, so the
// square reads them during the build while it holds focus. Its config
// consumes directional input, which keeps process_tabbing from taking
// the same keys as focus movement.
bool editor_vertical_keys(UIContextCore &ctx, UIActionPort actions,
                          HasColorSwatchState &state);

inline bool editor_vertical_keys(HasUIContext auto &ctx,
                                 HasColorSwatchState &state) {
  return editor_vertical_keys(ctx.core(), ctx.action_port(), state);
}

void editor_compare_row(UIContextCore &ctx, EntityParent row_pair, Color before,
                        Color after, const ComponentConfig &config,
                        float item_h);

inline void editor_compare_row(HasUIContext auto &ctx, EntityParent row_pair,
                               Color before, Color after,
                               const ComponentConfig &config, float item_h) {
  editor_compare_row(ctx.core(), row_pair, before, after, config, item_h);
}

bool editor_panel(UIContextCore &ctx, UIActionPort actions, HexField hex,
                  EntityParent body_pair, EntityID state_id,
                  HasColorSwatchState &state, Color &value,
                  const EditorLayout &layout, const ComponentConfig &config,
                  float item_h);

inline bool editor_panel(HasUIContext auto &ctx, EntityParent body_pair,
                         EntityID state_id, HasColorSwatchState &state,
                         Color &value, const EditorLayout &layout,
                         const ComponentConfig &config, float item_h) {
  return editor_panel(ctx.core(), ctx.action_port(), hex_field_for(ctx),
                      body_pair, state_id, state, value, layout, config,
                      item_h);
}
} // namespace color_swatch_detail

ElementResult color_swatch_button(UIContextCore &ctx, EntityParent ep_pair,
                                  Color value,
                                  ComponentConfig config = ComponentConfig());

ElementResult color_swatch_button(HasUIContext auto &ctx, EntityParent ep_pair,
                                  Color value,
                                  ComponentConfig config = ComponentConfig()) {
  return color_swatch_button(ctx.core(), ep_pair, value, std::move(config));
}

ElementResult color_channel_rows(UIContextCore &ctx,
                                 color_swatch_detail::HexField hex,
                                 EntityParent ep_pair, Color &value,
                                 ComponentConfig config = ComponentConfig());

ElementResult color_channel_rows(HasUIContext auto &ctx, EntityParent ep_pair,
                                 Color &value,
                                 ComponentConfig config = ComponentConfig()) {
  return color_channel_rows(ctx.core(), color_swatch_detail::hex_field_for(ctx),
                            ep_pair, value, std::move(config));
}

ElementResult color_swatch_inline(UIContextCore &ctx,
                                  color_swatch_detail::HexField hex,
                                  EntityParent ep_pair, Color &value,
                                  bool &open,
                                  ComponentConfig config = ComponentConfig());

ElementResult color_swatch_inline(HasUIContext auto &ctx, EntityParent ep_pair,
                                  Color &value, bool &open,
                                  ComponentConfig config = ComponentConfig()) {
  return color_swatch_inline(ctx.core(),
                             color_swatch_detail::hex_field_for(ctx), ep_pair,
                             value, open, std::move(config));
}

ElementResult color_preset_grid(UIContextCore &ctx,
                                color_swatch_detail::HexField hex,
                                EntityParent ep_pair, Color &value,
                                std::span<const Color> presets,
                                ComponentConfig config = ComponentConfig());

ElementResult color_preset_grid(HasUIContext auto &ctx, EntityParent ep_pair,
                                Color &value, std::span<const Color> presets,
                                ComponentConfig config = ComponentConfig()) {
  return color_preset_grid(ctx.core(), color_swatch_detail::hex_field_for(ctx),
                           ep_pair, value, presets, std::move(config));
}

// The preset shape: the swatch button opens an anchored panel of preset
// chips with a custom hex field below. Hovering a chip previews it on
// the anchor without touching the value; clicking publishes the pick,
// writes through and closes the panel. Typing a hex writes through and
// leaves the panel open, the same as the inline editor.
ElementResult color_swatch_presets(UIContextCore &ctx, UIActionPort actions,
                                   color_swatch_detail::HexField hex,
                                   EntityParent ep_pair, Color &value,
                                   bool &open, std::span<const Color> presets,
                                   ComponentConfig config = ComponentConfig());

ElementResult color_swatch_presets(HasUIContext auto &ctx, EntityParent ep_pair,
                                   Color &value, bool &open,
                                   std::span<const Color> presets,
                                   ComponentConfig config = ComponentConfig()) {
  return color_swatch_presets(ctx.core(), ctx.action_port(),
                              color_swatch_detail::hex_field_for(ctx), ep_pair,
                              value, open, presets, std::move(config));
}

// The popover editor shape: the swatch button opens an anchored panel
// with a saturation/value square, hue and alpha strips, a hex field,
// and before/after chips. Drags, arrow keys and hex edits write
// through; the panel stays open until the anchor, an outside press,
// or MenuBack dismisses it.
ElementResult color_swatch_editor(UIContextCore &ctx, UIActionPort actions,
                                  color_swatch_detail::HexField hex,
                                  EntityParent ep_pair, Color &value,
                                  bool &open,
                                  ComponentConfig config = ComponentConfig());

ElementResult color_swatch_editor(HasUIContext auto &ctx, EntityParent ep_pair,
                                  Color &value, bool &open,
                                  ComponentConfig config = ComponentConfig()) {
  return color_swatch_editor(ctx.core(), ctx.action_port(),
                             color_swatch_detail::hex_field_for(ctx), ep_pair,
                             value, open, std::move(config));
}

} // namespace afterhours::ui::imm

#ifndef AH_COMPILED
#include "color_swatch_impl.h"
#endif

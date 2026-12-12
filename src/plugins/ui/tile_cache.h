#pragma once

// An opt-in paint cache for the batched UI renderer, after Moritz Falk's
// Blick talk (https://www.youtube.com/watch?v=k7wUI4Fn-3o&t=661s): hash every
// draw command, bin the hashes into screen tiles, compare each tile with the
// previous frame, and repaint only the tiles whose hash changed. Immediate
// mode keeps rebuilding the UI; the cache is what makes that cheap to paint.
//
// Blick does this in compute shaders over SDF shapes. Here the same shape of
// pipeline runs on the CPU over the existing RenderCommandBuffer, because
// the default raylib/macOS backend is OpenGL 4.1 (no compute, no SSBOs) and
// the measured cost in this library is CPU submission, not GPU fill. Text,
// which the talk explicitly leaves out, is just another hashable command.
//
// Contract:
// - Call it inside the usual graphics::begin_frame()/end_frame() flow (or
//   against the default framebuffer), with no scissor or shader of your own
//   active. The command buffer's clips and blend pairs are flattened per
//   primitive. Any other bound framebuffer falls back to uncached rendering.
// - The cache texture is premultiplied and single-sample, like the graphics
//   render texture. Drawing straight into an MSAA window instead loses that
//   MSAA for the UI. Its alpha is real coverage, where raylib's default
//   blend squares alpha into the target (a 50% pixel over an opaque clear
//   leaves 191): RGB matches uncached rendering, and presenting the frame
//   texture no longer fades translucent UI a second time.
// - A hash covers command fields, not the pixels behind an id. Mutating a
//   texture's contents or filter, or replacing the face behind a font name,
//   needs invalidate(). Resize and render-scale changes are handled.
// - Custom callbacks, shaders, blur requests, background-dependent blend
//   modes (additive, multiplied, custom separate), capture::enable() and
//   non-finite commands render the whole frame uncached and dirty the cache,
//   rather than guessing at hidden state. Stats say which one it was.
// - E2E visible text is registered while collecting, so expect_text still
//   works on cached frames. capture::calls() is filled while drawing, which
//   is why capture bypasses the cache.
// - Raylib only for now. Sokol's render-target passes clear on begin and its
//   scissor is pipeline state, so a correct port is its own piece of work;
//   sokol, none and psx render uncached.

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

#include "../../core/hash.h"
#include "render_primitives.h"

namespace afterhours {
namespace ui {

struct TileCacheConfig {
  // Logical pixels. 128 makes 1280x720 sixty tiles: a hovered row repaints
  // one to four of them, while a full repaint pays sixty scissor flushes
  // rather than the 240 a 64px grid would. 256 repaints too much per hover.
  int tile_size = 128;
  bool debug_overlay = false;
};

enum struct TileCacheFallback {
  None,
  CustomCallback,
  Shader,
  Blur,
  BlendMode,
  Capture,
  InvalidCommand,
  UnsupportedBackend,
  UnsupportedTarget,
  NoRenderTarget,
};

struct TileCacheStats {
  size_t tiles_total = 0;
  size_t tiles_changed = 0;
  size_t primitives = 0;
  size_t binned_primitives = 0;
  size_t repainted_primitives = 0;
  size_t uncacheable_frames = 0;
  TileCacheFallback fallback = TileCacheFallback::None;
  bool cached = false;
};

namespace tile_cache_detail {

struct Hasher {
  std::uint64_t value = CORE_HASH_OFFSET_BASIS;
  bool ok = true;

  void mix(std::uint64_t v) {
    value = std::rotl(value ^ v, 27) * CORE_HASH_PRIME;
  }

  void integer(std::int64_t v) { mix(static_cast<std::uint64_t>(v)); }

  void real(float v) {
    if (!std::isfinite(v)) ok = false;
    mix(std::bit_cast<std::uint32_t>(v));
  }

  void color(Color c) {
    mix((std::uint64_t{c.r} << 24) | (std::uint64_t{c.g} << 16) |
        (std::uint64_t{c.b} << 8) | c.a);
  }

  void rect(RectangleType r) {
    real(r.x);
    real(r.y);
    real(r.width);
    real(r.height);
  }

  void string(const char *s) {
    if (!s) {
      ok = false;
      return;
    }
    size_t length = 0;
    for (; s[length]; ++length) {
      value ^= static_cast<unsigned char>(s[length]);
      value *= CORE_HASH_PRIME;
    }
    mix(length);
  }

  void texture(TextureType t) {
#ifdef AFTER_HOURS_USE_RAYLIB
    integer(t.id);
    integer(t.width);
    integer(t.height);
    integer(t.mipmaps);
    integer(t.format);
#elif defined(AFTER_HOURS_SOKOL)
    real(t.width);
    real(t.height);
    mix(t.img_id);
    mix(t.view_id);
    mix(t.sampler_id);
#elif defined(AFTER_HOURS_USE_PSX)
    real(t.width);
    real(t.height);
    mix(t.budget_id);
#else
    real(t.width);
    real(t.height);
#endif
  }

  void stroke_shadow(bool has_stroke, float thickness, Color stroke,
                     bool has_shadow, float shadow_x, float shadow_y,
                     Color shadow) {
    mix(has_stroke ? 1 : 0);
    real(thickness);
    color(stroke);
    mix(has_shadow ? 1 : 0);
    real(shadow_x);
    real(shadow_y);
    color(shadow);
  }
};

inline std::uint64_t hash_primitive(const RenderPrimitive &cmd,
                                    const std::optional<std::array<int, 4>> &clip,
                                    blend::Mode blend_mode, bool &ok) {
  Hasher h;
  h.integer(static_cast<int>(cmd.type));
  h.integer(cmd.layer);
  h.integer(static_cast<int>(blend_mode));
  h.mix(clip ? 1 : 0);
  if (clip)
    for (int v : *clip) h.integer(v);
  // Entity id is deliberately absent: ids are recycled, pixels are not.
  switch (cmd.type) {
  case RenderPrimitiveType::Line: {
    const auto &d = cmd.data.line;
    h.real(d.start.x);
    h.real(d.start.y);
    h.real(d.end.x);
    h.real(d.end.y);
    h.real(d.thickness);
    h.color(d.color);
    break;
  }
  case RenderPrimitiveType::Rectangle:
  case RenderPrimitiveType::RoundedRectangle: {
    const auto &d = cmd.data.rectangle;
    h.rect(d.rect);
    h.color(d.fill_color);
    h.real(d.roundness);
    h.integer(d.segments);
    h.mix(d.corners.to_ulong());
    h.real(d.rotation);
    h.real(d.rot_center_x);
    h.real(d.rot_center_y);
    break;
  }
  case RenderPrimitiveType::Border:
  case RenderPrimitiveType::RectangleOutline:
  case RenderPrimitiveType::RoundedRectangleOutline: {
    const auto &d = cmd.data.outline;
    h.rect(d.rect);
    h.color(d.color);
    h.real(d.roundness);
    h.integer(d.segments);
    h.mix(d.corners.to_ulong());
    h.integer(static_cast<int>(d.edge));
    h.real(d.thickness);
    h.real(d.rotation);
    h.real(d.rot_center_x);
    h.real(d.rot_center_y);
    break;
  }
  case RenderPrimitiveType::Text: {
    const auto &d = cmd.data.text;
    h.rect(d.rect);
    h.string(d.text);
    h.string(d.font_name);
    h.real(d.font_size);
    h.color(d.color);
    h.integer(static_cast<int>(d.alignment));
    h.real(d.rotation);
    h.real(d.rot_center_x);
    h.real(d.rot_center_y);
    h.stroke_shadow(d.has_stroke, d.stroke_thickness, d.stroke_color,
                    d.has_shadow, d.shadow_offset_x, d.shadow_offset_y,
                    d.shadow_color);
    h.real(d.letter_spacing);
    // An empty font name means "whatever is active", which a tile repaint
    // cannot know. The collector always resolves a name.
    if (!d.font_name || !d.font_name[0] || d.font_size <= 0.f) h.ok = false;
    break;
  }
  case RenderPrimitiveType::TextUnits: {
    const auto &d = cmd.data.text_units;
    h.rect(d.rect);
    h.string(d.font_name);
    h.mix(d.count);
    if (d.count > 0 && !d.units) h.ok = false;
    for (size_t i = 0; d.units && i < d.count; ++i) {
      const TextUnitInstance &u = d.units[i];
      h.string(u.text);
      h.real(u.x);
      h.real(u.y);
      h.real(u.font_size);
      h.color(u.color);
      h.real(u.rotation);
      if (u.font_size <= 0.f) h.ok = false;
    }
    h.real(d.letter_spacing);
    h.real(d.rotation);
    h.real(d.rot_center_x);
    h.real(d.rot_center_y);
    h.stroke_shadow(d.has_stroke, d.stroke_thickness, d.stroke_color,
                    d.has_shadow, d.shadow_offset_x, d.shadow_offset_y,
                    d.shadow_color);
    if (!d.font_name || !d.font_name[0]) h.ok = false;
    break;
  }
  case RenderPrimitiveType::Image: {
    const auto &d = cmd.data.image;
    h.rect(d.dest_rect);
    h.rect(d.source_rect);
    h.texture(d.texture);
    h.color(d.tint);
    h.integer(d.filter);
    h.real(d.rotation);
    h.real(d.rot_center_x);
    h.real(d.rot_center_y);
    break;
  }
  case RenderPrimitiveType::Ring: {
    const auto &d = cmd.data.ring;
    h.real(d.center_x);
    h.real(d.center_y);
    h.real(d.inner_radius);
    h.real(d.outer_radius);
    h.integer(d.segments);
    h.color(d.color);
    break;
  }
  case RenderPrimitiveType::RingSegment: {
    const auto &d = cmd.data.ring_segment;
    h.real(d.center_x);
    h.real(d.center_y);
    h.real(d.inner_radius);
    h.real(d.outer_radius);
    h.real(d.start_angle);
    h.real(d.end_angle);
    h.integer(d.segments);
    h.color(d.color);
    break;
  }
  case RenderPrimitiveType::NineSlice: {
    const auto &d = cmd.data.nine_slice;
    h.rect(d.rect);
    h.texture(d.texture);
    h.integer(d.left);
    h.integer(d.top);
    h.integer(d.right);
    h.integer(d.bottom);
    h.color(d.tint);
    break;
  }
  default:
    h.ok = false;
    break;
  }
  ok = h.ok;
  return h.value;
}

inline RectangleType normalized(RectangleType r) {
  if (r.width < 0.f) {
    r.x += r.width;
    r.width = -r.width;
  }
  if (r.height < 0.f) {
    r.y += r.height;
    r.height = -r.height;
  }
  return r;
}

inline RectangleType expanded(RectangleType r, float by) {
  return {r.x - by, r.y - by, r.width + by * 2.f, r.height + by * 2.f};
}

inline RectangleType joined(RectangleType a, RectangleType b) {
  const float x = std::min(a.x, b.x);
  const float y = std::min(a.y, b.y);
  return {x, y, std::max(a.x + a.width, b.x + b.width) - x,
          std::max(a.y + a.height, b.y + b.height) - y};
}

inline RectangleType intersected(RectangleType a, RectangleType b) {
  const float x = std::max(a.x, b.x);
  const float y = std::max(a.y, b.y);
  return {x, y, std::min(a.x + a.width, b.x + b.width) - x,
          std::min(a.y + a.height, b.y + b.height) - y};
}

inline RectangleType rotated_bounds(RectangleType r, float rotation,
                                    Vector2Type center) {
  if (std::abs(rotation) < 0.001f) return r;
  const float radians = rotation * DEG2RAD;
  const float c = std::cos(radians);
  const float s = std::sin(radians);
  float left = 0.f, top = 0.f, right = 0.f, bottom = 0.f;
  for (int i = 0; i < 4; ++i) {
    const float x = (i & 1 ? r.x + r.width : r.x) - center.x;
    const float y = (i & 2 ? r.y + r.height : r.y) - center.y;
    const float rx = center.x + x * c - y * s;
    const float ry = center.y + x * s + y * c;
    if (i == 0) {
      left = right = rx;
      top = bottom = ry;
    } else {
      left = std::min(left, rx);
      top = std::min(top, ry);
      right = std::max(right, rx);
      bottom = std::max(bottom, ry);
    }
  }
  return {left, top, right - left, bottom - top};
}

inline Vector2Type center_or(float cx, float cy, RectangleType r) {
  if (cx != 0.f || cy != 0.f) return {cx, cy};
  return {r.x + r.width * .5f, r.y + r.height * .5f};
}

// Measured ink, padded for bearings and italic overhang the advance box
// does not cover, plus stroke and shadow. Only unclipped text pays the
// measure: a scissor is already a hard bound, and labels carry their own.
inline RectangleType text_ink(Vector2Type position, Vector2Type size,
                              float font_size, bool has_stroke,
                              float stroke_thickness, bool has_shadow,
                              float shadow_x, float shadow_y) {
  RectangleType ink{position.x, position.y, size.x, size.y};
  if (has_shadow)
    ink = joined(ink, {position.x + shadow_x, position.y + shadow_y, size.x,
                       size.y});
  return expanded(ink, 2.f + font_size * .5f +
                           (has_stroke ? std::abs(stroke_thickness) : 0.f));
}

inline RectangleType unclipped_text_bounds(const RenderPrimitive &cmd,
                                           FontManager &fonts) {
  const auto &d = cmd.data.text;
  const Font font = fonts.find_font(d.font_name);
  const Vector2Type size =
      measure_text_utf8(font, d.text, d.font_size, 1.f + d.letter_spacing);
  Vector2Type position{d.rect.x,
                       d.rect.y + (d.rect.height - size.y) / 2.f};
  if (d.alignment == TextAlignment::Center)
    position.x = std::max(d.rect.x,
                          d.rect.x + (d.rect.width - size.x) / 2.f);
  else if (d.alignment == TextAlignment::Right)
    position.x = std::max(d.rect.x, d.rect.x + d.rect.width - size.x);
  const RectangleType ink = text_ink(
      position, size, d.font_size, d.has_stroke, d.stroke_thickness,
      d.has_shadow, d.shadow_offset_x, d.shadow_offset_y);
  return rotated_bounds(ink, d.rotation, {d.rot_center_x, d.rot_center_y});
}

inline RectangleType unclipped_text_units_bounds(const RenderPrimitive &cmd,
                                                 FontManager &fonts) {
  const auto &d = cmd.data.text_units;
  const Font font = fonts.find_font(d.font_name);
  std::optional<RectangleType> bounds;
  for (size_t i = 0; i < d.count; ++i) {
    const TextUnitInstance &u = d.units[i];
    const Vector2Type size = measure_text_utf8(
        font, u.text, u.font_size, 1.f + d.letter_spacing);
    const Vector2Type position{d.rect.x + u.x,
                               d.rect.y + u.y + (d.rect.height - size.y) / 2.f};
    const RectangleType ink = text_ink(
        position, size, u.font_size, d.has_stroke, d.stroke_thickness,
        d.has_shadow, d.shadow_offset_x, d.shadow_offset_y);
    const Vector2Type center =
        u.rotation != 0.f
            ? Vector2Type{position.x + size.x / 2.f,
                          position.y + size.y / 2.f}
            : Vector2Type{d.rot_center_x, d.rot_center_y};
    const RectangleType unit =
        rotated_bounds(ink, d.rotation + u.rotation, center);
    bounds = bounds ? joined(*bounds, unit) : unit;
  }
  return bounds.value_or(RectangleType{});
}

// Conservative, pre-clip: two logical pixels of antialiasing slack on
// shapes, real expansion where a draw grows its rect (outline thickness
// rings, line width, ring radius, text stroke/shadow). Overestimating
// repaints a tile; underestimating leaves stale pixels.
inline RectangleType primitive_bounds(
    const RenderPrimitive &cmd, FontManager &fonts,
    const std::optional<std::array<int, 4>> &clip) {
  constexpr float PAD = 2.f;
  switch (cmd.type) {
  case RenderPrimitiveType::Line: {
    const auto &d = cmd.data.line;
    const float x = std::min(d.start.x, d.end.x);
    const float y = std::min(d.start.y, d.end.y);
    return expanded(
        {x, y, std::abs(d.end.x - d.start.x), std::abs(d.end.y - d.start.y)},
        std::abs(d.thickness) * .5f + PAD);
  }
  case RenderPrimitiveType::Rectangle:
  case RenderPrimitiveType::RoundedRectangle: {
    const auto &d = cmd.data.rectangle;
    return rotated_bounds(expanded(normalized(d.rect), PAD), d.rotation,
                          center_or(d.rot_center_x, d.rot_center_y, d.rect));
  }
  case RenderPrimitiveType::Border:
    // draw_uniform_border paints inside the rect and ignores rotation.
    return expanded(normalized(cmd.data.outline.rect), PAD);
  case RenderPrimitiveType::RectangleOutline:
  case RenderPrimitiveType::RoundedRectangleOutline: {
    const auto &d = cmd.data.outline;
    return rotated_bounds(
        expanded(normalized(d.rect), std::abs(d.thickness) + PAD), d.rotation,
        center_or(d.rot_center_x, d.rot_center_y, d.rect));
  }
  case RenderPrimitiveType::Text:
    if (clip)
      return {static_cast<float>((*clip)[0]), static_cast<float>((*clip)[1]),
              static_cast<float>((*clip)[2]), static_cast<float>((*clip)[3])};
    return unclipped_text_bounds(cmd, fonts);
  case RenderPrimitiveType::TextUnits:
    if (clip)
      return {static_cast<float>((*clip)[0]), static_cast<float>((*clip)[1]),
              static_cast<float>((*clip)[2]), static_cast<float>((*clip)[3])};
    return unclipped_text_units_bounds(cmd, fonts);
  case RenderPrimitiveType::Image: {
    const auto &d = cmd.data.image;
    // render_image passes the dest size as the texture origin, so the quad
    // lands a whole dest up and to the left of dest_rect (position_texture
    // compensates when it builds the command). Rotation still defaults to
    // dest_rect's centre.
    const RectangleType drawn{d.dest_rect.x - d.dest_rect.width,
                              d.dest_rect.y - d.dest_rect.height,
                              d.dest_rect.width, d.dest_rect.height};
    return rotated_bounds(expanded(normalized(drawn), PAD), d.rotation,
                          center_or(d.rot_center_x, d.rot_center_y, d.dest_rect));
  }
  case RenderPrimitiveType::Ring: {
    const auto &d = cmd.data.ring;
    const float r =
        std::max(std::abs(d.inner_radius), std::abs(d.outer_radius));
    return expanded({d.center_x - r, d.center_y - r, r * 2.f, r * 2.f}, PAD);
  }
  case RenderPrimitiveType::RingSegment: {
    const auto &d = cmd.data.ring_segment;
    const float r =
        std::max(std::abs(d.inner_radius), std::abs(d.outer_radius));
    return expanded({d.center_x - r, d.center_y - r, r * 2.f, r * 2.f}, PAD);
  }
  case RenderPrimitiveType::NineSlice:
    return expanded(normalized(cmd.data.nine_slice.rect), PAD);
  default:
    return {};
  }
}

struct Entry {
  size_t command = 0;
  std::uint64_t hash = 0;
  RectangleType bounds{};
  std::optional<std::array<int, 4>> clip;
  blend::Mode blend_mode = blend::Mode::Alpha;
};

struct Flattened {
  TileCacheFallback fallback = TileCacheFallback::None;
  const char *last_font = nullptr;
  size_t primitives = 0;
};

// One pass in paint order, with the buffer's own state rules: a scissor
// start replaces the active clip, an end clears it, and a blend end returns
// to Alpha. None of them is a stack in BatchedRenderer either.
inline Flattened flatten(const RenderCommandBuffer &buffer, FontManager &fonts,
                         int width, int height, std::vector<Entry> &entries) {
  Flattened out;
  entries.clear();
  std::optional<std::array<int, 4>> clip;
  blend::Mode blend_mode = blend::Mode::Alpha;
  const RectangleType surface{0.f, 0.f, static_cast<float>(width),
                              static_cast<float>(height)};
  const auto &commands = buffer.commands();
  for (size_t i = 0; i < commands.size(); ++i) {
    const RenderPrimitive &cmd = commands[i];
    switch (cmd.type) {
    case RenderPrimitiveType::ScissorStart: {
      // Clamped to the surface, which is all of a clip that can paint.
      const std::int64_t left =
          std::clamp<std::int64_t>(cmd.data.scissor.x, 0, width);
      const std::int64_t top =
          std::clamp<std::int64_t>(cmd.data.scissor.y, 0, height);
      const std::int64_t right = std::clamp<std::int64_t>(
          static_cast<std::int64_t>(cmd.data.scissor.x) + cmd.data.scissor.width,
          0, width);
      const std::int64_t bottom = std::clamp<std::int64_t>(
          static_cast<std::int64_t>(cmd.data.scissor.y) + cmd.data.scissor.height,
          0, height);
      clip = std::array<int, 4>{static_cast<int>(left), static_cast<int>(top),
                                static_cast<int>(right - left),
                                static_cast<int>(bottom - top)};
      continue;
    }
    case RenderPrimitiveType::ScissorEnd:
      clip.reset();
      continue;
    case RenderPrimitiveType::ShaderStart:
      if (cmd.data.shader.shader && cmd.data.shader.shader->id != 0) {
        out.fallback = TileCacheFallback::Shader;
        return out;
      }
      continue;
    case RenderPrimitiveType::ShaderEnd:
      continue;
    case RenderPrimitiveType::BlendStart:
      blend_mode = cmd.data.blend.mode;
      continue;
    case RenderPrimitiveType::BlendEnd:
      blend_mode = blend::Mode::Alpha;
      continue;
    case RenderPrimitiveType::Custom:
      if ((cmd.data.custom.fn_ctx && *cmd.data.custom.fn_ctx) ||
          (cmd.data.custom.fn && *cmd.data.custom.fn)) {
        out.fallback = TileCacheFallback::CustomCallback;
        return out;
      }
      continue;
    default:
      break;
    }
    ++out.primitives;
    if (blend_mode != blend::Mode::Alpha &&
        blend_mode != blend::Mode::AlphaPremultiply) {
      // Additive and multiplied read the background the tile does not have;
      // custom separate factors are not even in the command.
      out.fallback = TileCacheFallback::BlendMode;
      return out;
    }
    if (cmd.type == RenderPrimitiveType::Text) {
      if (cmd.data.text.font_name && cmd.data.text.font_name[0])
        out.last_font = cmd.data.text.font_name;
      if (cmd.data.text.text && !cmd.data.text.text[0]) continue;
    }
    if (cmd.type == RenderPrimitiveType::TextUnits) {
      if (cmd.data.text_units.font_name && cmd.data.text_units.font_name[0])
        out.last_font = cmd.data.text_units.font_name;
      if (cmd.data.text_units.count == 0) continue;
    }
    bool ok = true;
    const std::uint64_t hash = hash_primitive(cmd, clip, blend_mode, ok);
    if (!ok) {
      out.fallback = TileCacheFallback::InvalidCommand;
      return out;
    }
    RectangleType bounds = primitive_bounds(cmd, fonts, clip);
    if (!std::isfinite(bounds.x) || !std::isfinite(bounds.y) ||
        !std::isfinite(bounds.width) || !std::isfinite(bounds.height)) {
      out.fallback = TileCacheFallback::InvalidCommand;
      return out;
    }
    std::optional<std::array<int, 4>> entry_clip = clip;
    if (clip) {
      const RectangleType clip_rect{static_cast<float>((*clip)[0]),
                                    static_cast<float>((*clip)[1]),
                                    static_cast<float>((*clip)[2]),
                                    static_cast<float>((*clip)[3])};
      // Text is excluded: its clipped bounds are the clip, so containment
      // would prove nothing about the glyphs.
      if (cmd.type != RenderPrimitiveType::Text &&
          cmd.type != RenderPrimitiveType::TextUnits &&
          bounds.x >= clip_rect.x && bounds.y >= clip_rect.y &&
          bounds.x + bounds.width <= clip_rect.x + clip_rect.width &&
          bounds.y + bounds.height <= clip_rect.y + clip_rect.height)
        entry_clip.reset();
      bounds = intersected(bounds, clip_rect);
    }
    bounds = intersected(bounds, surface);
    if (bounds.width <= 0.f || bounds.height <= 0.f) continue;
    entries.push_back(Entry{i, hash, bounds, entry_clip, blend_mode});
  }
  return out;
}

} // namespace tile_cache_detail

class TileCachedRenderer {
public:
  explicit TileCachedRenderer(TileCacheConfig config = {}) : config(config) {
    this->config.tile_size = std::clamp(this->config.tile_size, 16, 1024);
  }

  TileCachedRenderer(const TileCachedRenderer &) = delete;
  TileCachedRenderer &operator=(const TileCachedRenderer &) = delete;

  ~TileCachedRenderer() {
#ifdef AFTER_HOURS_USE_RAYLIB
    // A bumped epoch means the context is already gone.
    if (target.id != 0 && context_epoch == graphics::context_epoch())
      unload_render_texture(target);
#endif
  }

  void invalidate() { all_dirty = true; }

  [[nodiscard]] const TileCacheStats &stats() const { return statistics; }

  [[nodiscard]] TileCacheConfig cache_config() const { return config; }

  TileCacheStats render(const RenderCommandBuffer &buffer, FontManager &fonts,
                        int logical_width, int logical_height,
                        bool blur_requested = false) {
    const size_t uncacheable = statistics.uncacheable_frames;
    statistics = {};
    statistics.uncacheable_frames = uncacheable;
#if !defined(AFTER_HOURS_USE_RAYLIB)
    (void)logical_width;
    (void)logical_height;
    (void)blur_requested;
    return fall_back(TileCacheFallback::UnsupportedBackend, buffer, fonts);
#else
    if (logical_width <= 0 || logical_height <= 0)
      return fall_back(TileCacheFallback::InvalidCommand, buffer, fonts);
    if (capture::enabled())
      return fall_back(TileCacheFallback::Capture, buffer, fonts);
    if (blur_requested)
      return fall_back(TileCacheFallback::Blur, buffer, fonts);
    if (blend::current() != blend::Mode::Alpha)
      return fall_back(TileCacheFallback::BlendMode, buffer, fonts);

    const unsigned outer_fbo = raylib::rlGetActiveFramebuffer();
    graphics::RenderTextureType &outer = graphics::get_render_texture();
    const bool outer_is_render_texture =
        outer.id != 0 && outer_fbo == outer.id;
    if ((outer_fbo != 0 && !outer_is_render_texture) ||
        (outer_fbo == 0 && graphics::is_headless()))
      return fall_back(TileCacheFallback::UnsupportedTarget, buffer, fonts);

    const tile_cache_detail::Flattened flat = tile_cache_detail::flatten(
        buffer, fonts, logical_width, logical_height, entries);
    statistics.primitives = flat.primitives;
    if (flat.fallback != TileCacheFallback::None)
      return fall_back(flat.fallback, buffer, fonts);
    statistics.binned_primitives = entries.size();

    const int scale = std::max(1, graphics::render_scale());
    if (!ensure_target(logical_width, logical_height, scale))
      return fall_back(TileCacheFallback::NoRenderTarget, buffer, fonts);
    bin_entries();
    statistics.tiles_total = bins.size();
    statistics.tiles_changed = changed_tiles.size();
    if (!changed_tiles.empty())
      repaint(buffer, fonts, outer, outer_is_render_texture, scale);
    composite();
    if (config.debug_overlay) draw_overlay();

    // Drawing text sets the active font; a fully cached frame must leave the
    // same one behind for tooltips and debug overlays.
    if (flat.last_font) fonts.set_active(flat.last_font);
    std::swap(previous_hashes, current_hashes);
    all_dirty = false;
    statistics.cached = true;
    return statistics;
#endif
  }

private:
  TileCacheStats fall_back(TileCacheFallback reason,
                           const RenderCommandBuffer &buffer,
                           FontManager &fonts) {
    all_dirty = true;
    statistics.fallback = reason;
    statistics.cached = false;
    ++statistics.uncacheable_frames;
    batched.render(buffer, fonts);
    return statistics;
  }

  void bin_entries() {
    const int tile = config.tile_size;
    for (auto &bin : bins) bin.clear();
    for (size_t i = 0; i < entries.size(); ++i) {
      const RectangleType b = entries[i].bounds;
      const int x0 = std::clamp(static_cast<int>(std::floor(b.x / tile)), 0,
                                grid_width - 1);
      const int y0 = std::clamp(static_cast<int>(std::floor(b.y / tile)), 0,
                                grid_height - 1);
      const int x1 = std::clamp(
          static_cast<int>(std::floor((b.x + b.width) / tile)), x0,
          grid_width - 1);
      const int y1 = std::clamp(
          static_cast<int>(std::floor((b.y + b.height) / tile)), y0,
          grid_height - 1);
      for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
          bins[static_cast<size_t>(y * grid_width + x)].push_back(
              static_cast<int>(i));
    }
    current_hashes.resize(bins.size());
    changed_tiles.clear();
    for (size_t t = 0; t < bins.size(); ++t) {
      tile_cache_detail::Hasher h;
      for (int i : bins[t]) h.mix(entries[static_cast<size_t>(i)].hash);
      h.mix(bins[t].size());
      current_hashes[t] = h.value;
      if (all_dirty || t >= previous_hashes.size() ||
          previous_hashes[t] != h.value)
        changed_tiles.push_back(static_cast<int>(t));
    }
  }

#ifdef AFTER_HOURS_USE_RAYLIB
  static void logical_projection(int width, int height) {
    raylib::rlDrawRenderBatchActive();
    raylib::rlMatrixMode(RL_PROJECTION);
    raylib::rlLoadIdentity();
    raylib::rlOrtho(0, width, height, 0, 0.0, 1.0);
    raylib::rlMatrixMode(RL_MODELVIEW);
    raylib::rlLoadIdentity();
  }

  bool ensure_target(int width, int height, int scale) {
    if (context_epoch != graphics::context_epoch()) {
      target = {};
      previous_hashes.clear();
      all_dirty = true;
      context_epoch = graphics::context_epoch();
    }
    if (target.id == 0 || width != surface_width || height != surface_height ||
        scale != surface_scale) {
      if (target.id != 0) unload_render_texture(target);
      target = load_render_texture(width * scale, height * scale);
      if (target.id == 0) return false;
      raylib::SetTextureFilter(target.texture, raylib::TEXTURE_FILTER_POINT);
      surface_width = width;
      surface_height = height;
      surface_scale = scale;
      previous_hashes.clear();
      all_dirty = true;
    }
    grid_width = (width + config.tile_size - 1) / config.tile_size;
    grid_height = (height + config.tile_size - 1) / config.tile_size;
    bins.resize(static_cast<size_t>(grid_width * grid_height));
    return true;
  }

  void repaint(const RenderCommandBuffer &buffer, FontManager &fonts,
               graphics::RenderTextureType &outer,
               bool outer_is_render_texture, int scale) {
    begin_texture_mode(target);
    logical_projection(surface_width, surface_height);
    const auto &commands = buffer.commands();
    for (int t : changed_tiles) {
      const int tile = config.tile_size;
      const int x = (t % grid_width) * tile;
      const int y = (t / grid_width) * tile;
      const std::array<int, 4> tile_rect{x, y, std::min(tile, surface_width - x),
                                         std::min(tile, surface_height - y)};
      std::array<int, 4> active_scissor = tile_rect;
      begin_scissor_mode(x, y, tile_rect[2], tile_rect[3]);
      graphics::clear_background(colors::BLANK);
      std::optional<blend::Mode> active_blend;
      for (int i : bins[static_cast<size_t>(t)]) {
        const tile_cache_detail::Entry &entry =
            entries[static_cast<size_t>(i)];
        // Clip lazily: the tile scissor alone serves until a primitive's own
        // clip actually cuts the tile.
        std::array<int, 4> wanted = tile_rect;
        if (entry.clip) {
          const int left = std::max(tile_rect[0], (*entry.clip)[0]);
          const int top = std::max(tile_rect[1], (*entry.clip)[1]);
          const int right = std::min(tile_rect[0] + tile_rect[2],
                                     (*entry.clip)[0] + (*entry.clip)[2]);
          const int bottom = std::min(tile_rect[1] + tile_rect[3],
                                      (*entry.clip)[1] + (*entry.clip)[3]);
          wanted = {left, top, right - left, bottom - top};
          if (wanted[2] <= 0 || wanted[3] <= 0) continue;
        }
        if (wanted != active_scissor) {
          begin_scissor_mode(wanted[0], wanted[1], wanted[2], wanted[3]);
          active_scissor = wanted;
        }
        if (active_blend != entry.blend_mode) {
          // Straight alpha in, premultiplied stored: alpha accumulates as
          // coverage (One) rather than coverage squared, so compositing
          // does not multiply translucent UI twice.
          blend::Separate separate;
          if (entry.blend_mode == blend::Mode::AlphaPremultiply)
            separate.src_rgb = blend::Factor::One;
          set_blend_mode_separate(separate);
          active_blend = entry.blend_mode;
        }
        batched.render_primitive(commands[entry.command], fonts);
        ++statistics.repainted_primitives;
      }
    }
    end_scissor_mode();
    set_blend_mode(blend::Mode::Alpha);
    end_texture_mode();
    if (outer_is_render_texture) {
      // end_texture_mode goes to the default framebuffer; the frame's own
      // render texture and its logical projection have to come back.
      begin_texture_mode(outer);
      logical_projection(outer.texture.width / scale,
                         outer.texture.height / scale);
    }
  }

  void composite() {
    blend::Separate premultiplied;
    premultiplied.src_rgb = blend::Factor::One;
    set_blend_mode_separate(premultiplied);
    draw_texture_pro(
        target.texture,
        RectangleType{0.f, 0.f, static_cast<float>(target.texture.width),
                      -static_cast<float>(target.texture.height)},
        RectangleType{0.f, 0.f, static_cast<float>(surface_width),
                      static_cast<float>(surface_height)},
        Vector2Type{0.f, 0.f}, 0.f, colors::WHITE, -1);
    set_blend_mode(blend::Mode::Alpha);
  }

  void draw_overlay() {
    const int tile = config.tile_size;
    for (int t : changed_tiles) {
      const float x = static_cast<float>((t % grid_width) * tile);
      const float y = static_cast<float>((t / grid_width) * tile);
      draw_rectangle(
          RectangleType{x, y,
                        static_cast<float>(std::min(
                            tile, surface_width - static_cast<int>(x))),
                        static_cast<float>(std::min(
                            tile, surface_height - static_cast<int>(y)))},
          Color{255, 64, 64, 64});
    }
    const Color grid{255, 255, 255, 48};
    for (int x = tile; x < surface_width; x += tile)
      draw_line_ex({static_cast<float>(x), 0.f},
                   {static_cast<float>(x), static_cast<float>(surface_height)},
                   1.f, grid);
    for (int y = tile; y < surface_height; y += tile)
      draw_line_ex({0.f, static_cast<float>(y)},
                   {static_cast<float>(surface_width), static_cast<float>(y)},
                   1.f, grid);
  }
#endif

  TileCacheConfig config;
  TileCacheStats statistics;
  BatchedRenderer batched;
  std::vector<tile_cache_detail::Entry> entries;
  std::vector<std::vector<int>> bins;
  std::vector<std::uint64_t> current_hashes;
  std::vector<std::uint64_t> previous_hashes;
  std::vector<int> changed_tiles;
  int grid_width = 0;
  int grid_height = 0;
  int surface_width = 0;
  int surface_height = 0;
  int surface_scale = 1;
  bool all_dirty = true;
  std::uint64_t context_epoch = graphics::context_epoch();
#ifdef AFTER_HOURS_USE_RAYLIB
  graphics::RenderTextureType target{};
#endif
};

} // namespace ui
} // namespace afterhours

#pragma once

// The ledger's raylib half (../../gpu_memory.h), in its own header because the
// windowed and headless backends, the font helper and the drawing helpers all
// create GPU objects and none of them may include the others.

#include <algorithm>
#include <cstddef>

#include "../../gpu_memory.h"
#include "../../graphics_common.h"

namespace afterhours::gpu_ledger {

// The whole chain, in the texture's own format: a compressed texture stays
// compressed in the count, and a font atlas with mipmaps is a third larger
// than its base level.
inline std::size_t raylib_texture_bytes(const raylib::Texture2D &texture) {
  if (texture.id == 0 || texture.width <= 0 || texture.height <= 0)
    return 0;
  std::size_t bytes = 0;
  for (int mip = 0; mip < std::max(1, texture.mipmaps); ++mip) {
    const int size = raylib::GetPixelDataSize(
        std::max(texture.width >> mip, 1), std::max(texture.height >> mip, 1),
        texture.format);
    if (size > 0)
      bytes += static_cast<std::size_t>(size);
  }
  return bytes;
}

inline void record_raylib_texture(const raylib::Texture2D &texture) {
  record(Resource::Texture, texture.id, raylib_texture_bytes(texture));
}

inline void erase_raylib_texture(const raylib::Texture2D &texture) {
  erase(Resource::Texture, texture.id);
}

// Colour plus depth. Raylib's depth attachment is a renderbuffer whose format
// the handle does not describe -- rlLoadTextureDepth asks GL for a 32-bit depth
// renderbuffer -- so it is four bytes a pixel and counted under its own kind,
// since a renderbuffer and a texture can carry the same GL name.
inline void record_raylib_render_texture(const raylib::RenderTexture2D &rt) {
  if (rt.id == 0)
    return;
  record_raylib_texture(rt.texture);
  if (rt.depth.id != 0)
    record(Resource::Renderbuffer, rt.depth.id,
           static_cast<std::size_t>(std::max(0, rt.depth.width)) *
               static_cast<std::size_t>(std::max(0, rt.depth.height)) * 4);
}

inline void erase_raylib_render_texture(const raylib::RenderTexture2D &rt) {
  erase_raylib_texture(rt.texture);
  erase(Resource::Renderbuffer, rt.depth.id);
}

inline raylib::RenderTexture2D load_render_texture(int width, int height) {
  const raylib::RenderTexture2D rt = raylib::LoadRenderTexture(width, height);
  record_raylib_render_texture(rt);
  return rt;
}

inline void unload_render_texture(raylib::RenderTexture2D rt) {
  erase_raylib_render_texture(rt);
  raylib::UnloadRenderTexture(rt);
}

} // namespace afterhours::gpu_ledger

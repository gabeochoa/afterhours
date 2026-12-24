#pragma once

#include <algorithm>
#include <cstddef>

#include "../../gpu_memory.h"
#include "../../graphics_common.h"

namespace afterhours::gpu_ledger {

inline std::size_t raylib_texture_bytes(const raylib::Texture2D &texture) {
  if (texture.id == 0 || texture.width <= 0 || texture.height <= 0)
    return 0;
  return mip_chain_bytes(texture.width, texture.height, texture.mipmaps,
                         [&](int w, int h) {
                           return raylib::GetPixelDataSize(w, h, texture.format);
                         });
}

inline void record_raylib_texture(const raylib::Texture2D &texture) {
  record(Resource::Texture, texture.id, raylib_texture_bytes(texture));
}

inline void erase_raylib_texture(const raylib::Texture2D &texture) {
  erase(Resource::Texture, texture.id);
}

inline raylib::RenderTexture2D load_render_texture(int width, int height) {
  const raylib::RenderTexture2D rt = raylib::LoadRenderTexture(width, height);
  if (rt.id != 0) {
    record_raylib_texture(rt.texture);
    if (rt.depth.id != 0) // 32-bit depth renderbuffer; the handle doesn't say so
      record(Resource::Renderbuffer, rt.depth.id,
             static_cast<std::size_t>(std::max(0, rt.depth.width)) *
                 static_cast<std::size_t>(std::max(0, rt.depth.height)) * 4);
  }
  return rt;
}

inline void unload_render_texture(raylib::RenderTexture2D rt) {
  erase_raylib_texture(rt.texture);
  erase(Resource::Renderbuffer, rt.depth.id);
  raylib::UnloadRenderTexture(rt);
}

} // namespace afterhours::gpu_ledger

#pragma once

#include "../../low_level_state.h"

namespace afterhours {
namespace detail_lowlevel {

inline TextureType backend_load_texture_depth(int w, int h,
                                              bool render_buffer) {
  TextureType tex{};
  tex.id = raylib::rlLoadTextureDepth(w, h, render_buffer);
  tex.width = w;
  tex.height = h;
  tex.mipmaps = 1;
  return tex;
}

} // namespace detail_lowlevel
} // namespace afterhours

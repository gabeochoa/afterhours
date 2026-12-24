#pragma once

#include "../../logging.h"
#include "../../low_level_state.h"

#include <GLES3/gl3.h>
#include <emscripten/html5.h>

namespace afterhours {
namespace detail_lowlevel {

inline TextureType backend_load_texture_depth(int w, int h,
                                              bool render_buffer) {
  TextureType tex{};
  // Raylib asks WebGL2 for unsized GL_DEPTH_COMPONENT (ES3 still takes its
  // ES2 path), which it rejects; WebGL1 keeps raylib's extension path.
  EmscriptenWebGLContextAttributes attributes;
  const EMSCRIPTEN_WEBGL_CONTEXT_HANDLE context =
      emscripten_webgl_get_current_context();
  if (context > 0 &&
      emscripten_webgl_get_context_attributes(context, &attributes) ==
          EMSCRIPTEN_RESULT_SUCCESS &&
      attributes.majorVersion >= 2) {
    while (glGetError() != GL_NO_ERROR) {
    }
    GLuint id = 0;
    if (render_buffer) {
      GLint bound = 0;
      glGetIntegerv(GL_RENDERBUFFER_BINDING, &bound);
      glGenRenderbuffers(1, &id);
      glBindRenderbuffer(GL_RENDERBUFFER, id);
      glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
      glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(bound));
    } else {
      GLint bound = 0;
      glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
      glGenTextures(1, &id);
      glBindTexture(GL_TEXTURE_2D, id);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, w, h, 0,
                   GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(bound));
    }
    if (const GLenum error = glGetError(); error != GL_NO_ERROR) {
      log_error("load_texture_depth: WebGL2 depth {}x{} failed with GL "
                "error {}",
                w, h, error);
      if (id) {
        if (render_buffer)
          glDeleteRenderbuffers(1, &id);
        else
          glDeleteTextures(1, &id);
      }
      id = 0;
    }
    tex.id = id;
    tex.width = w;
    tex.height = h;
    tex.mipmaps = 1;
    return tex;
  }
  tex.id = raylib::rlLoadTextureDepth(w, h, render_buffer);
  tex.width = w;
  tex.height = h;
  tex.mipmaps = 1;
  return tex;
}

} // namespace detail_lowlevel
} // namespace afterhours

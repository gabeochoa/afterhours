#pragma once

#include <string>

// Sokol MSL fragments only (AfterhoursFragmentIn, pass coords); raylib GLSL.

namespace afterhours::graphics {

enum class ShaderDialect { Glsl, Metal };

struct ShaderSourceDesc {
  const char *vertex = nullptr;
  const char *fragment = nullptr;
  ShaderDialect dialect = ShaderDialect::Glsl;
  // Declared textures must draw via draw_shader_texture(), others must not.
  bool sampled_texture = false;
  const char *label = nullptr;
};

namespace shader_source_detail {
// Both backends capture their compiler's log the same way.
inline std::string &last_error() {
  static std::string error;
  return error;
}
inline std::string *&log_capture() {
  static std::string *capture = nullptr;
  return capture;
}
inline void note_compiler_log(const char *message) {
  if (!log_capture() || !message || !*message)
    return;
  if (!log_capture()->empty())
    *log_capture() += "\n";
  *log_capture() += message;
}
} // namespace shader_source_detail

} // namespace afterhours::graphics

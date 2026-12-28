#pragma once

#include <algorithm>
#include <cctype>
#include <format>
#include <span>
#include <string_view>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include "../config.h"
#include "../drawing_helpers.h"
#include "../graphics.h"
#include "files.h"
#include "terminal/commands.h"

namespace afterhours {
namespace effects {

inline TextureType texture_of(graphics::RenderTextureType &rt) {
#ifdef AFTER_HOURS_SOKOL
  return TextureType{static_cast<float>(rt.width), static_cast<float>(rt.height),
                     rt.color_img_id, rt.tex_view_id, rt.sampler_id};
#else
  return rt.texture;
#endif
}

inline float texture_width(graphics::RenderTextureType &rt) {
#ifdef AFTER_HOURS_SOKOL
  return static_cast<float>(rt.width);
#else
  return static_cast<float>(rt.texture.width);
#endif
}

inline float texture_height(graphics::RenderTextureType &rt) {
#ifdef AFTER_HOURS_SOKOL
  return static_cast<float>(rt.height);
#else
  return static_cast<float>(rt.texture.height);
#endif
}

struct ShaderSources {
  std::string vertex;   // empty = backend default vertex shader
  std::string fragment;
};

struct ShaderFiles {
  std::string vertex_path;   // empty = backend default vertex shader
  std::string fragment_path;
};

// ---------------------------------------------------------------------------
// Shader #include
//
// GLSL has no include, so every game ends up with the same lighting code
// pasted into each fragment shader, and then with four versions of it. The
// resolver expands `#include "lighting.glsl"` on its own line, relative to
// the file doing the including, as deep as eight levels.
//
// Line numbers survive it. The output carries #line directives whose source
// numbers index into `files`, so a driver error naming source 2, line 17
// means files[2] at line 17 rather than a line in a file nobody wrote. A
// #version line stays first, where GLSL wants it, and the numbering starts
// after it.
struct ShaderSource {
  bool ok = false;
  std::string source;
  std::vector<std::string> files; // #line source numbers index into this
  std::string error;              // one line, ready to log
  std::string error_file;
  int error_line = 0;
};

namespace detail {
inline std::string shader_path_key(std::string_view path) {
  // Normalised, not made absolute: files::read_string can be answering from
  // an asset pack, and a path it knows shouldn't become one it doesn't.
  return std::filesystem::path(path).lexically_normal().string();
}

// The path in `#include "x"`, "" for a line that isn't an include, and
// nullopt for one that's trying to be and isn't. A commented-out include is
// just a comment.
inline std::optional<std::string> include_target(std::string_view line) {
  size_t i = 0;
  while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
    i++;
  if (line.substr(i, 8) != "#include") return std::string{};
  const size_t q1 = line.find('"', i + 8);
  const size_t q2 = q1 == std::string_view::npos ? q1 : line.find('"', q1 + 1);
  if (q1 == std::string_view::npos || q2 == std::string_view::npos ||
      q2 == q1 + 1)
    return std::nullopt;
  return std::string(line.substr(q1 + 1, q2 - q1 - 1));
}

inline bool resolve_into(const std::string &path, const std::string &text,
                         bool included, ShaderSource &out,
                         std::vector<std::string> &stack) {
  const auto fail = [&](int line, const std::string &message) {
    out.error_file = path;
    out.error_line = line;
    out.error = std::format("{}:{}: {}", path, line, message);
    return false;
  };
  int id = static_cast<int>(std::find(out.files.begin(), out.files.end(), path) -
                            out.files.begin());
  if (id == static_cast<int>(out.files.size())) out.files.push_back(path);

  std::vector<std::string_view> lines;
  for (size_t pos = 0; pos <= text.size();) {
    const size_t eol = text.find('\n', pos);
    if (eol == std::string::npos) {
      if (pos < text.size()) lines.push_back(std::string_view(text).substr(pos));
      break;
    }
    lines.push_back(std::string_view(text).substr(pos, eol - pos));
    pos = eol + 1;
  }

  size_t first = 0;
  if (!lines.empty() && lines[0].starts_with("#version")) {
    if (included)
      return fail(1, "an included file can't carry #version; the shader that "
                     "includes it owns that line");
    out.source += lines[0];
    out.source += "\n";
    first = 1;
  }
  out.source += std::format("#line {} {}\n", first + 1, id);

  const std::filesystem::path dir = std::filesystem::path(path).parent_path();
  for (size_t i = first; i < lines.size(); i++) {
    const int line = static_cast<int>(i) + 1;
    const auto target = include_target(lines[i]);
    if (!target)
      return fail(line, "malformed #include; write #include \"file.glsl\"");
    if (target->empty()) {
      out.source += lines[i];
      out.source += "\n";
      continue;
    }
    const std::string child = shader_path_key((dir / *target).string());
    if (std::find(stack.begin(), stack.end(), child) != stack.end()) {
      std::string chain;
      for (const std::string &step : stack)
        chain += std::filesystem::path(step).filename().string() + " -> ";
      return fail(line, std::format("include cycle: {}{}", chain,
                                    std::filesystem::path(child).filename().string()));
    }
    if (stack.size() >= 8)
      return fail(line, "includes nested past eight levels");
    const auto child_text = files::read_string(child);
    if (!child_text)
      return fail(line, std::format("can't read included file '{}'", child));
    stack.push_back(child);
    const bool ok = resolve_into(child, *child_text, true, out, stack);
    stack.pop_back();
    if (!ok) return false;
    out.source += std::format("#line {} {}\n", line + 1, id);
  }
  return true;
}
} // namespace detail

// Reads `path` and expands its includes. On failure `error` names the file
// and line that caused it, which for a missing include is the line asking
// for it, not the file that isn't there.
inline ShaderSource resolve_shader_includes(std::string_view path) {
  ShaderSource out;
  const std::string key = detail::shader_path_key(path);
  const auto text = files::read_string(key);
  if (!text) {
    out.error_file = key;
    out.error = std::format("{}: can't read shader file", key);
    return out;
  }
  std::vector<std::string> stack{key};
  out.ok = detail::resolve_into(key, *text, false, out, stack);
  if (!out.ok) out.source.clear();
  return out;
}

// The same for a shader the game holds in memory, whose includes are relative
// to `base_directory`. `name` is what errors and `files` call it.
inline ShaderSource resolve_shader_includes_from(std::string_view source,
                                                 std::string_view base_directory,
                                                 std::string_view name = "<memory>") {
  ShaderSource out;
  const std::string key =
      (std::filesystem::path(detail::shader_path_key(base_directory)) /
       std::filesystem::path(name).filename())
          .string();
  std::vector<std::string> stack{key};
  out.ok = detail::resolve_into(key, std::string(source), false, out, stack);
  if (!out.ok) out.source.clear();
  return out;
}


struct Effect {
  std::string name;
  std::string path;     // fragment file (file mode)
  std::string vs_path;  // vertex file (file mode, may be empty)
  ShaderSources sources; // memory mode
  bool from_memory = false;
  graphics::ShaderType shader{};
  bool loaded = false;
  std::unordered_map<std::string, int> locations;
  std::unordered_map<std::string, int> attrib_locations;
  struct PreviousValue {
    int type = 0;
    float v[16] = {};
    int n = 0;
    bool valid = false;
  };
  std::unordered_map<std::string, PreviousValue> last_values;
  std::unordered_map<std::string, int> last_ints;
  std::unordered_map<std::string, unsigned int> last_textures;
  int upload_count = 0;

  static Effect load(const std::string &name, const std::string &file = "") {
    Effect e;
    e.name = name;
    e.path = files::get_resource_path("shaders", file.empty() ? name + ".fs" : file).string();
    e.reload();
    registry().push_back(&e);
    return e;
  }

  static Effect load_files(const std::string &name, ShaderFiles files_) {
    Effect e;
    e.name = name;
    e.path = files::get_resource_path("shaders", files_.fragment_path).string();
    if (!files_.vertex_path.empty())
      e.vs_path = files::get_resource_path("shaders", files_.vertex_path).string();
    e.reload();
    registry().push_back(&e);
    return e;
  }

  static Effect load_from_memory(const std::string &name,
                                 ShaderSources sources_) {
    Effect e;
    e.name = name;
    e.sources = std::move(sources_);
    e.from_memory = true;
    e.reload();
    registry().push_back(&e);
    return e;
  }

  ~Effect() {
    auto &r = registry();
    std::erase(r, this);
    // Keyed on the handle rather than `loaded`: a fallback program isn't
    // loaded, but raylib still allocated a location table for it.
    if (shader.id != 0)
      graphics::unload_shader(shader);
  }
  Effect() = default;
  Effect(const Effect &) = delete;
  Effect &operator=(const Effect &) = delete;
  Effect(Effect &&other) noexcept { *this = std::move(other); }
  Effect &operator=(Effect &&other) noexcept {
    if (this == &other)
      return *this;
    auto &r = registry();
    std::erase(r, &other);
    std::erase(r, this);
    if (shader.id != 0)
      graphics::unload_shader(shader);
    name = std::move(other.name);
    path = std::move(other.path);
    vs_path = std::move(other.vs_path);
    sources = std::move(other.sources);
    from_memory = other.from_memory;
    shader = other.shader;
    loaded = other.loaded;
    locations = std::move(other.locations);
    attrib_locations = std::move(other.attrib_locations);
    last_values = std::move(other.last_values);
    last_ints = std::move(other.last_ints);
    last_textures = std::move(other.last_textures);
    upload_count = other.upload_count;
    other.upload_count = 0;
    other.loaded = false;
    other.shader = graphics::ShaderType{};
    r.push_back(this);
    return *this;
  }

  // The resolver above, in the shape this used to have. Kept because games
  // call it; `stack` is the resolver's business now.
  static bool expand_includes(const std::string &file_path, std::string &out,
                              std::vector<std::string> &stack) {
    (void)stack;
    const ShaderSource resolved = resolve_shader_includes(file_path);
    if (!resolved.ok) {
      log_error("effects: {}", resolved.error);
      return false;
    }
    out = resolved.source;
    return true;
  }

  void reload() {
    if (shader.id != 0)
      graphics::unload_shader(shader);
    locations.clear();
    attrib_locations.clear();
    last_values.clear();
    last_ints.clear();
    last_textures.clear();
    upload_count = 0;
    loaded = false;
    if (from_memory) {
      shader = graphics::load_shader_from_memory_named(
          name, sources.vertex.empty() ? nullptr : sources.vertex.c_str(),
          sources.fragment.c_str());
    } else {
#ifdef AFTER_HOURS_SOKOL
      // Sokol shaders are precompiled and matched by file name; GLSL
      // include expansion does not apply (the backend fails closed on
      // vertex shaders and unknown fragment files).
      shader = graphics::load_shader_named(
          name, vs_path.empty() ? nullptr : vs_path.c_str(), path.c_str());
#else
      const ShaderSource fs = resolve_shader_includes(path);
      const ShaderSource vs =
          vs_path.empty() ? ShaderSource{true} : resolve_shader_includes(vs_path);
      if (!fs.ok || !vs.ok) {
        // This never reaches the backend, so the loader can't record it.
        // Without this, a renamed .fs passes expect_no_shader_failures.
        const std::string &error = fs.ok ? vs.error : fs.error;
        log_error("effects: {}", error);
        graphics::record_shader_failure(name, vs_path, path, error);
        return;
      }
      const std::string &fs_code = fs.source;
      const std::string &vs_code = vs.source;
      shader = graphics::load_shader_from_memory_named(
          name, vs_code.empty() ? nullptr : vs_code.c_str(),
          fs_code.c_str());
#endif
    }
    // Not `shader.id != 0`: raylib's fallback program has an id, and an
    // effect wearing it would draw unshaded while reporting itself fine.
    loaded = graphics::is_shader_valid(shader);
    if (!loaded)
      log_error("effects: could not load shader '{}' from {}", name,
                from_memory ? std::string("<memory>") : path);
  }

  bool ok() const { return loaded; }

  int location(const char *uniform) {
    auto it = locations.find(uniform);
    if (it != locations.end())
      return it->second;
    const int loc = graphics::get_shader_location(shader, uniform);
    locations.emplace(uniform, loc);
    return loc;
  }

  int attrib_location(const char *attrib) {
    auto it = attrib_locations.find(attrib);
    if (it != attrib_locations.end())
      return it->second;
    const int loc = graphics::get_shader_location_attrib(shader, attrib);
    attrib_locations.emplace(attrib, loc);
    return loc;
  }

  void upload(const char *uniform, int type, const float *data, int n) {
    PreviousValue &last = last_values[uniform];
    if (last.valid && last.type == type && last.n == n &&
        std::equal(data, data + n, last.v,
                   [](float a, float b) { return a == b; }))
      return;
    graphics::set_shader_value(shader, location(uniform), data, type);
    upload_count++;
    std::copy(data, data + n, last.v);
    last.type = type;
    last.n = n;
    last.valid = true;
  }

  void set(const char *uniform, float v) {
    if (loaded)
      upload(uniform, graphics::SHADER_UNIFORM_FLOAT, &v, 1);
  }
  void set(const char *uniform, Vector2Type v) {
    const float arr[2] = {v.x, v.y};
    if (loaded)
      upload(uniform, graphics::SHADER_UNIFORM_VEC2, arr, 2);
  }
  void set(const char *uniform, Vector3Type v) {
    const float arr[3] = {v.x, v.y, v.z};
    if (loaded)
      upload(uniform, graphics::SHADER_UNIFORM_VEC3, arr, 3);
  }
  void set(const char *uniform, Vector4Type v) {
    const float arr[4] = {v.x, v.y, v.z, v.w};
    if (loaded)
      upload(uniform, graphics::SHADER_UNIFORM_VEC4, arr, 4);
  }
  void set(const char *uniform, ColorType c) {
    const float arr[4] = {c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f};
    if (loaded)
      upload(uniform, graphics::SHADER_UNIFORM_VEC4, arr, 4);
  }

  // Named set_int, not a set(int) overload: set(name, 1.0) must keep
  // resolving to the float overload unambiguously.
  void set_int(const char *uniform, int v) {
    if (!loaded)
      return;
    auto it = last_ints.find(uniform);
    if (it != last_ints.end() && it->second == v)
      return;
    graphics::set_shader_value(shader, location(uniform), &v,
                               graphics::SHADER_UNIFORM_INT);
    upload_count++;
    last_ints[uniform] = v;
  }

  void set(const char *uniform, MatrixType mat) {
    if (!loaded)
      return;
    const float arr[16] = {mat.m0, mat.m1, mat.m2,  mat.m3,  mat.m4,  mat.m5,
                           mat.m6, mat.m7, mat.m8,  mat.m9,  mat.m10, mat.m11,
                           mat.m12, mat.m13, mat.m14, mat.m15};
    PreviousValue &last = last_values[uniform];
    if (last.valid && last.n == 16 &&
        std::equal(arr, arr + 16, last.v,
                   [](float a, float b) { return a == b; }))
      return;
    graphics::set_shader_value_matrix(shader, location(uniform), mat);
    upload_count++;
    std::copy(arr, arr + 16, last.v);
    last.n = 16;
    last.valid = true;
  }

  void set_array(const char *uniform, std::span<const float> values,
                 int type) {
    if (!loaded || values.empty())
      return;
    graphics::set_shader_value_v(shader, location(uniform), values.data(),
                                 type, static_cast<int>(values.size()));
    upload_count++;
  }
  void set_array(const char *uniform, std::span<const int> values, int type) {
    if (!loaded || values.empty())
      return;
    graphics::set_shader_value_v(shader, location(uniform), values.data(),
                                 type, static_cast<int>(values.size()));
    upload_count++;
  }

  void set_texture(const char *uniform, TextureType tex) {
    if (!loaded)
      return;
#ifdef AFTER_HOURS_SOKOL
    const unsigned int key = tex.img_id;
#else
    const unsigned int key = tex.id;
#endif
    auto it = last_textures.find(uniform);
    if (it != last_textures.end() && it->second == key)
      return;
    graphics::set_shader_value_texture(shader, location(uniform), tex);
    upload_count++;
    last_textures[uniform] = key;
  }

  struct Scope {
    bool active = false;
    explicit Scope(Effect &e) : active(e.loaded) {
      if (active)
        graphics::begin_shader_mode(e.shader);
    }
    ~Scope() {
      if (active)
        graphics::end_shader_mode();
    }
  };

  static std::vector<Effect *> &registry() {
    static std::vector<Effect *> effects;
    return effects;
  }
};

struct BlurPass {
  Effect effect;
  graphics::RenderTextureType a{};
  graphics::RenderTextureType b{};
  int w = 0, h = 0;
  bool ready = false;

  BlurPass() : effect(Effect::load("blur")) {}
  ~BlurPass() {
    if (ready) {
      unload_render_texture(a);
      unload_render_texture(b);
    }
  }

  void ensure(int width, int height) {
    if (ready && width == w && height == h)
      return;
    if (ready) {
      unload_render_texture(a);
      unload_render_texture(b);
    }
    w = std::max(1, width);
    h = std::max(1, height);
    a = load_render_texture(w, h);
    b = load_render_texture(w, h);
    graphics::set_render_texture_filter(a, graphics::TEXTURE_FILTER_BILINEAR);
    graphics::set_render_texture_filter(b, graphics::TEXTURE_FILTER_BILINEAR);
#ifndef AFTER_HOURS_SOKOL
    auto ta = texture_of(a), tb = texture_of(b);
    set_texture_wrap(ta, TEXTURE_WRAP_CLAMP);
    set_texture_wrap(tb, TEXTURE_WRAP_CLAMP);
#endif
    ready = true;
  }

  static bool usable(const Effect &effect, float radius, RectangleType rect) {
    return effect.ok() && radius >= 0.25f && rect.width >= 2.f && rect.height >= 2.f;
  }

  static RectangleType clamp_to(RectangleType rect, float fw, float fh) {
    rect.x = std::clamp(rect.x, 0.f, fw);
    rect.y = std::clamp(rect.y, 0.f, fh);
    rect.width = std::min(rect.width, fw - rect.x);
    rect.height = std::min(rect.height, fh - rect.y);
    return rect;
  }

  void blur_a(float radius) {
    const RectangleType half{0.f, 0.f, static_cast<float>(w), static_cast<float>(h)};
    const ColorType white{255, 255, 255, 255};
#ifdef AFTER_HOURS_SOKOL
    begin_texture_mode(b);
    blur_render_texture(a, b, radius / 6.46f / static_cast<float>(w), 0.f);
    end_texture_mode();
    begin_texture_mode(a);
    blur_render_texture(b, a, 0.f, radius / 6.46f / static_cast<float>(h));
    end_texture_mode();
    return;
#endif
    begin_texture_mode(b);
    effect.set("direction", Vector2Type{radius / 6.46f / static_cast<float>(w), 0.f});
    {
      Effect::Scope scope(effect);
      draw_texture_pro(texture_of(a), {0.f, 0.f, half.width, -half.height}, half, {0.f, 0.f}, 0.f, white);
    }
    end_texture_mode();

    begin_texture_mode(a);
    effect.set("direction", Vector2Type{0.f, radius / 6.46f / static_cast<float>(h)});
    {
      Effect::Scope scope(effect);
      draw_texture_pro(texture_of(b), {0.f, 0.f, half.width, -half.height}, half, {0.f, 0.f}, 0.f, white);
    }
    end_texture_mode();
  }

  void apply(graphics::RenderTextureType &frame, RectangleType rect, float radius) {
    radius = std::clamp(radius, 0.f, 8.f);
    if (!usable(effect, radius, rect))
      return;
    const float fw = texture_width(frame);
    const float fh = texture_height(frame);
    rect = clamp_to(rect, fw, fh);
    end_texture_mode();
    ensure(static_cast<int>(rect.width / 2.f), static_cast<int>(rect.height / 2.f));
    const RectangleType half{0.f, 0.f, static_cast<float>(w), static_cast<float>(h)};
    const RectangleType src{rect.x, fh - rect.y - rect.height, rect.width, -rect.height};
    const ColorType white{255, 255, 255, 255};

    begin_texture_mode(a);
#ifdef AFTER_HOURS_SOKOL
    {
      const TexturedQuadParams quad{{0.f, 0.f},
                                    {0.f, 0.f},
                                    {half.width, half.height},
                                    {half.width, half.height},
                                    {rect.x / fw, 1.f - (rect.y + rect.height) / fh},
                                    {rect.width / fw, rect.height / fh}};
      textured_quad_render_texture(frame, a, quad);
    }
#else
    draw_texture_pro(texture_of(frame), src, half, {0.f, 0.f}, 0.f, white);
#endif
    end_texture_mode();

    blur_a(radius);

    begin_texture_mode(frame);
#ifdef AFTER_HOURS_SOKOL
    {
      const TexturedQuadParams quad{{0.f, 0.f},
                                    {rect.x, rect.y},
                                    {rect.width, rect.height},
                                    {fw, fh},
                                    {0.f, 1.f},
                                    {1.f, -1.f}};
      textured_quad_render_texture(a, frame, quad);
    }
    return;
#endif
    draw_texture_pro(texture_of(a), {0.f, 0.f, half.width, -half.height}, rect, {0.f, 0.f}, 0.f, white);
  }

  void apply_screen(RectangleType rect, float radius, float pixel_scale, Vector2Type screen_px) {
    radius = std::clamp(radius, 0.f, 8.f);
    if (!usable(effect, radius, rect) || pixel_scale <= 0.f)
      return;
    rect = clamp_to(rect, screen_px.x / pixel_scale, screen_px.y / pixel_scale);
    const RectangleType src{rect.x * pixel_scale, screen_px.y - (rect.y + rect.height) * pixel_scale,
                            rect.width * pixel_scale, rect.height * pixel_scale};
    ensure(static_cast<int>(src.width / 2.f), static_cast<int>(src.height / 2.f));
    copy_screen_to_render_texture(a, src);
    blur_a(radius);
    const RectangleType half{0.f, 0.f, static_cast<float>(w), static_cast<float>(h)};
    draw_texture_pro(texture_of(a), {0.f, 0.f, half.width, -half.height}, rect, {0.f, 0.f}, 0.f, {255, 255, 255, 255});
  }
};

// Sixteen point lights, because a street has more than four lanterns and a
// town at night is mostly the ones you can see. The uniform names and the
// helper didn't move: a shader still carrying a copied four-light chunk
// reads the first four and ignores the rest, since GLSL drops uniforms a
// program doesn't declare.
inline constexpr const char *SCENE_LIGHTS_GLSL = R"(
uniform vec3 ahSunDirection;
uniform vec3 ahSunColor;
uniform vec3 ahAmbientColor;
uniform vec3 ahFogColor;
uniform float ahFogNear;
uniform float ahFogFar;
uniform vec3 ahCameraPos;
uniform vec3 ahPointPos[16];
uniform vec3 ahPointColor[16];
uniform float ahPointRange[16];
uniform float ahPointCount;
vec3 ah_apply_scene_lights(vec3 albedo, vec3 world_pos, vec3 world_normal) {
  vec3 n = normalize(world_normal);
  vec3 lit = albedo * (ahAmbientColor + ahSunColor * max(dot(n, -normalize(ahSunDirection)), 0.0));
  for (int i = 0; i < 16; i++) {
    if (float(i) >= ahPointCount) break;
    vec3 to_light = ahPointPos[i] - world_pos;
    float d = length(to_light);
    float falloff = clamp(1.0 - d / max(ahPointRange[i], 0.001), 0.0, 1.0);
    lit += albedo * ahPointColor[i] * falloff * max(dot(n, to_light / max(d, 0.001)), 0.0);
  }
  if (ahFogFar <= ahFogNear) return lit;
  float f = clamp((distance(world_pos, ahCameraPos) - ahFogNear) / (ahFogFar - ahFogNear), 0.0, 1.0);
  return mix(lit, ahFogColor, f);
}
)";

struct SceneLights {
  struct Point {
    Vector3Type position{};
    ColorType color{255, 255, 255, 255};
    float range = 10.f;
  };
  Vector3Type sun_direction{-0.4f, -1.f, -0.3f};
  ColorType sun{255, 245, 230, 255};
  ColorType ambient{110, 120, 140, 255};
  ColorType fog{135, 190, 230, 255};
  float fog_near = 0.f;
  float fog_far = 0.f;
  Vector3Type camera_pos{};
  static constexpr int MAX_POINTS = 16;
  Point points[MAX_POINTS]{};
  int point_count = 0;

  // Fills `points` with the lights nearest `from`, nearest first, and
  // returns how many landed. A town can hold hundreds of lanterns and a
  // shader can hold sixteen, so something has to choose; distance to the
  // camera is the choice that doesn't pop as you walk. Ties keep the order
  // you passed in, so the same town always selects the same lights.
  int select_nearest(std::span<const Point> all, Vector3Type from) {
    std::vector<size_t> order(all.size());
    for (size_t i = 0; i < all.size(); i++) order[i] = i;
    const auto distance2 = [&](size_t i) {
      const Vector3Type p = all[i].position;
      // A light out of its own range of the camera still lights a wall the
      // camera can see, so rank by distance alone and let range do its own
      // work in the shader.
      const float x = p.x - from.x, y = p.y - from.y, z = p.z - from.z;
      return x * x + y * y + z * z;
    };
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return distance2(a) < distance2(b); });
    point_count = std::min(static_cast<int>(all.size()), MAX_POINTS);
    for (int i = 0; i < point_count; i++)
      points[i] = all[order[static_cast<size_t>(i)]];
    return point_count;
  }

  void apply_to(Effect &e) const {
    auto rgb = [](ColorType c) { return Vector3Type{c.r / 255.f, c.g / 255.f, c.b / 255.f}; };
    e.set("ahSunDirection", sun_direction);
    e.set("ahSunColor", rgb(sun));
    e.set("ahAmbientColor", rgb(ambient));
    e.set("ahFogColor", rgb(fog));
    e.set("ahFogNear", fog_near);
    e.set("ahFogFar", fog_far);
    e.set("ahCameraPos", camera_pos);
    const int count = std::clamp(point_count, 0, MAX_POINTS);
    e.set("ahPointCount", static_cast<float>(count));
    // Only the live lights. The shader stops at the count, so uploading the
    // other twelve would be work nobody reads.
    for (int i = 0; i < count; i++) {
      e.set(std::format("ahPointPos[{}]", i).c_str(), points[i].position);
      e.set(std::format("ahPointColor[{}]", i).c_str(), rgb(points[i].color));
      e.set(std::format("ahPointRange[{}]", i).c_str(), points[i].range);
    }
  }
};

inline int apply_scene_lights(const SceneLights &lights) {
  int count = 0;
  for (Effect *e : Effect::registry())
    if (e && e->ok()) {
      lights.apply_to(*e);
      count++;
    }
  return count;
}

inline int reload_all() {
  int count = 0;
  for (Effect *e : Effect::registry()) {
    e->reload();
    count += e->ok() ? 1 : 0;
  }
  return count;
}

inline terminal::Command reload_command() {
  return terminal::Command{
      .name = "shaders",
      .help = "shaders reload: reload every effect shader from disk",
      .run = [](terminal::Arguments args) -> terminal::Result {
        if (args.empty() || args.front() != "reload")
          return terminal::Result{.text = "usage: shaders reload", .success = false};
        const int ok = reload_all();
        return terminal::Result{.text = std::to_string(ok) + " shader(s) reloaded"};
      },
      .completions = {"reload"},
  };
}

} // namespace effects
} // namespace afterhours

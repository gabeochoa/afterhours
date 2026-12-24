#pragma once

#include <algorithm>
#include <filesystem>
#include <functional>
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

  // Expand `#include "file"` lines relative to the including file's
  // directory, recursively. Returns false (and logs) on a missing file,
  // an include cycle, or nesting past the depth cap.
  static bool expand_includes(const std::string &file_path, std::string &out,
                              std::vector<std::string> &stack) {
    if (std::find(stack.begin(), stack.end(), file_path) != stack.end()) {
      log_error("effects: shader include cycle at '{}'", file_path);
      return false;
    }
    if (stack.size() >= 8) {
      log_error("effects: shader include depth exceeded at '{}'", file_path);
      return false;
    }
    const auto text = files::read_string(file_path);
    if (!text) {
      log_error("effects: could not read shader file '{}'", file_path);
      return false;
    }
    stack.push_back(file_path);
    const std::filesystem::path dir =
        std::filesystem::path(file_path).parent_path();
    std::string result;
    size_t pos = 0;
    while (pos < text->size()) {
      const size_t eol = text->find('\n', pos);
      const std::string line =
          text->substr(pos, eol == std::string::npos ? std::string::npos
                                                      : eol - pos);
      const size_t inc = line.find("#include");
      bool expanded = false;
      if (inc != std::string::npos) {
        const size_t q1 = line.find('"', inc);
        const size_t q2 =
            q1 == std::string::npos ? q1 : line.find('"', q1 + 1);
        if (q1 != std::string::npos && q2 != std::string::npos) {
          std::string inner;
          if (!expand_includes(
                  (dir / line.substr(q1 + 1, q2 - q1 - 1)).string(), inner,
                  stack)) {
            stack.pop_back();
            return false;
          }
          result += inner;
          result += "\n";
          expanded = true;
        }
      }
      if (!expanded) {
        result += line;
        result += "\n";
      }
      if (eol == std::string::npos)
        break;
      pos = eol + 1;
    }
    stack.pop_back();
    out = std::move(result);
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
      std::string fs_code, vs_code;
      std::vector<std::string> stack;
      if (!expand_includes(path, fs_code, stack) ||
          (!vs_path.empty() && !expand_includes(vs_path, vs_code, stack))) {
        // This never reaches the backend, so the loader can't record it.
        // Without this, a renamed .fs passes expect_no_shader_failures.
        graphics::record_shader_failure(
            name, vs_path, path,
            "could not read or expand the shader files (see log)");
        return;
      }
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

namespace detail {
inline graphics::RenderTextureType make_target(int w, int h) {
  auto rt = load_render_texture(w, h);
  graphics::set_render_texture_filter(rt, graphics::TEXTURE_FILTER_BILINEAR);
#ifndef AFTER_HOURS_SOKOL
  auto t = texture_of(rt);
  set_texture_wrap(t, TEXTURE_WRAP_CLAMP);
#endif
  return rt;
}
} // namespace detail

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
    a = detail::make_target(w, h);
    b = detail::make_target(w, h);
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

#ifdef AFTER_HOURS_USE_RAYLIB
// An ordered chain of full-screen shader passes, which is the shape
// kart's shader_pass_registry / multipass_renderer kept rebuilding
// around raw raylib calls. BlurPass above proved the ping-pong blit for
// one hard-coded effect; this lets a game name its own passes, turn
// them off, and get the result back without owning intermediate
// targets. It isn't a render graph: one input, each enabled pass reads
// what the pass before it wrote, one output, and that's the whole
// model. A pass that needs a second input can bind it as a texture
// uniform in its callback.
//
// Raylib only, for the same reason Effect's GLSL is: sokol shaders are
// precompiled pipelines, so there's no arbitrary fragment shader to run
// a pass with there. The offscreen layers in #308 would be the natural
// place to hang a chain, but they aren't on main, so this scopes over
// what is -- render textures and Effect -- and a caller can apply a
// chain to whatever target a layer hands it later.
struct ShaderPasses {
  struct Pass {
    std::string name;
    Effect effect;
    // Called with the target size right before the pass draws, so a
    // blur can derive its texel step and a vignette its aspect.
    std::function<void(Effect &, int, int)> set_uniforms;
    bool enabled = true;
  };

  std::vector<Pass> passes;
  // What the last apply() actually did, for debug overlays and tests
  // that shouldn't have to infer it from pixels alone.
  std::vector<std::string> last_order;
  int last_skipped = 0;

  ~ShaderPasses() { release_targets(); }
  ShaderPasses() = default;
  ShaderPasses(const ShaderPasses &) = delete;
  ShaderPasses &operator=(const ShaderPasses &) = delete;

  // Names are how passes get toggled, so a duplicate is refused rather
  // than shadowing the pass that's already there.
  bool add(std::string name, Effect effect,
            std::function<void(Effect &, int, int)> set_uniforms = {}) {
    if (find(name))
      return false;
    passes.push_back(Pass{std::move(name), std::move(effect),
                          std::move(set_uniforms), true});
    return true;
  }

  Pass *find(const std::string &name) {
    for (auto &pass : passes)
      if (pass.name == name)
        return &pass;
    return nullptr;
  }
  const Pass *find(const std::string &name) const {
    for (const auto &pass : passes)
      if (pass.name == name)
        return &pass;
    return nullptr;
  }
  bool set_enabled(const std::string &name, bool enabled) {
    Pass *pass = find(name);
    if (!pass)
      return false;
    pass->enabled = enabled;
    return true;
  }
  bool is_enabled(const std::string &name) const {
    const Pass *pass = find(name);
    return pass && pass->enabled;
  }
  bool remove(const std::string &name) {
    const auto before = passes.size();
    std::erase_if(passes,
                  [&](const Pass &p) { return p.name == name; });
    return passes.size() != before;
  }
  std::string describe() const {
    std::string out;
    for (const auto &pass : passes)
      out += pass.name + (pass.enabled ? " on" : " off") +
             (pass.effect.ok() ? "" : " (shader failed)") + "\n";
    return out;
  }

  void resize(int width, int height) {
    width = std::max(1, width);
    height = std::max(1, height);
    if (ready_ && width == w_ && height == h_)
      return;
    release_targets();
    w_ = width;
    h_ = height;
    targets_[0] = detail::make_target(w_, h_);
    targets_[1] = detail::make_target(w_, h_);
    ready_ = true;
  }
  int width() const { return w_; }
  int height() const { return h_; }

  // Runs the enabled passes over input and returns the target holding
  // the result. The intermediates follow the input's size, so a window
  // resize needs no call here. When nothing runs -- every pass disabled
  // or broken -- the input itself comes back, so compositing the return
  // value is always safe. The result stays valid until the next apply()
  // or resize(). A shader that failed to load is skipped, not drawn
  // with raylib's fallback program.
  graphics::RenderTextureType &apply(graphics::RenderTextureType &input) {
    last_order.clear();
    last_skipped = 0;
    const int w = static_cast<int>(texture_width(input));
    const int h = static_cast<int>(texture_height(input));
    if (w <= 0 || h <= 0)
      return input;
    graphics::RenderTextureType *current = &input;
    int next = 0;
    for (auto &pass : passes) {
      if (!pass.enabled || !pass.effect.ok()) {
        last_skipped++;
        continue;
      }
      resize(w, h); // first pass that runs pays for the targets
      graphics::RenderTextureType &out = targets_[next];
      if (pass.set_uniforms)
        pass.set_uniforms(pass.effect, w, h);
      begin_texture_mode(out);
      {
        Effect::Scope scope(pass.effect);
        // Negative source height, as in BlurPass: render textures are
        // stored bottom-up, and each pass has to land upright for the
        // next one to read it upright.
        draw_texture_pro(texture_of(*current),
                         {0.f, 0.f, static_cast<float>(w),
                          -static_cast<float>(h)},
                         {0.f, 0.f, static_cast<float>(w),
                          static_cast<float>(h)},
                         {0.f, 0.f}, 0.f, ColorType{255, 255, 255, 255});
      }
      end_texture_mode();
      current = &out;
      next ^= 1;
      last_order.push_back(pass.name);
    }
    return *current;
  }

private:
  graphics::RenderTextureType targets_[2]{};
  int w_ = 0, h_ = 0;
  bool ready_ = false;
  void release_targets() {
    if (!ready_)
      return;
    unload_render_texture(targets_[0]);
    unload_render_texture(targets_[1]);
    targets_[0] = targets_[1] = {};
    ready_ = false;
  }
};
#endif // AFTER_HOURS_USE_RAYLIB

inline constexpr const char *SCENE_LIGHTS_GLSL = R"(
uniform vec3 ahSunDirection;
uniform vec3 ahSunColor;
uniform vec3 ahAmbientColor;
uniform vec3 ahFogColor;
uniform float ahFogNear;
uniform float ahFogFar;
uniform vec3 ahCameraPos;
uniform vec3 ahPointPos[4];
uniform vec3 ahPointColor[4];
uniform float ahPointRange[4];
uniform float ahPointCount;
vec3 ah_apply_scene_lights(vec3 albedo, vec3 world_pos, vec3 world_normal) {
  vec3 n = normalize(world_normal);
  vec3 lit = albedo * (ahAmbientColor + ahSunColor * max(dot(n, -normalize(ahSunDirection)), 0.0));
  for (int i = 0; i < 4; i++) {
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
  Point points[4]{};
  int point_count = 0;

  void apply_to(Effect &e) const {
    auto rgb = [](ColorType c) { return Vector3Type{c.r / 255.f, c.g / 255.f, c.b / 255.f}; };
    e.set("ahSunDirection", sun_direction);
    e.set("ahSunColor", rgb(sun));
    e.set("ahAmbientColor", rgb(ambient));
    e.set("ahFogColor", rgb(fog));
    e.set("ahFogNear", fog_near);
    e.set("ahFogFar", fog_far);
    e.set("ahCameraPos", camera_pos);
    e.set("ahPointCount", static_cast<float>(std::clamp(point_count, 0, 4)));
    for (int i = 0; i < 4; i++) {
      const std::string base = "ahPoint";
      e.set((base + "Pos[" + std::to_string(i) + "]").c_str(), points[i].position);
      e.set((base + "Color[" + std::to_string(i) + "]").c_str(), rgb(points[i].color));
      e.set((base + "Range[" + std::to_string(i) + "]").c_str(), points[i].range);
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

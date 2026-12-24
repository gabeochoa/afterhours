#pragma once

// Failed loads store nothing; taken names keep first; reload loads replacement first.
// None loads fail; PSX textures charge budget, fonts/shaders fail; sokol shaders are precompiled only.
// FontLibrary is raw drawing; UI stays FontManager for fallbacks and invalidation.

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "../drawing_helpers.h"
#include "../font_helper.h"
#include "../graphics_common.h"
// graphics.h errors without a backend.
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../graphics.h"
#define AFTERHOURS_ASSET_LIBRARIES_HAVE_SHADERS 1
#endif
#include "../library.h"
#include "../logging.h"
#include "../shader_failures.h"
#include "../singleton.h"

namespace afterhours {

namespace asset_libraries_detail {

inline bool readable(const char *path, const char *what) {
  std::error_code error;
  if (path && std::filesystem::is_regular_file(path, error))
    return true;
  log_error("{}: no file at '{}'", what, path ? path : "(null)");
  return false;
}

inline bool texture_loaded(TextureType texture) {
  OwnedTexture probe(texture);
  const bool valid = probe.valid();
  (void)probe.release();
  return valid && texture.width > 0 && texture.height > 0;
}

}

SINGLETON_FWD(TextureLibrary)
struct TextureLibrary {
  SINGLETON(TextureLibrary)

  bool load(const char *filename, const char *name) {
    if (impl.contains(name)) {
      log_warn("TextureLibrary: '{}' is already loaded, ignoring {}", name,
               filename);
      return false;
    }
    auto texture = load_file(filename, name);
    if (!texture)
      return false;
    (void)impl.add(name, *texture);
    return true;
  }

  bool reload(const char *filename, const char *name) {
    if (!impl.contains(name))
      return load(filename, name);
    auto texture = load_file(filename, name);
    if (!texture)
      return false;
    impl.unload(impl.get(name));
    impl.storage[name] = *texture;
    return true;
  }

  [[nodiscard]] TextureType &get(const std::string &name) {
    return impl.get(name);
  }
  [[nodiscard]] const TextureType &get(const std::string &name) const {
    return impl.get(name);
  }
  using Handle = Library<TextureType>::Handle;
  [[nodiscard]] Handle intern(const std::string &name) {
    return impl.intern(name);
  }
  [[nodiscard]] TextureType &get(Handle handle) { return impl.get(handle); }
  [[nodiscard]] bool contains(Handle handle) const {
    return impl.contains(handle);
  }
  [[nodiscard]] bool contains(const std::string &name) const {
    return impl.contains(name);
  }
  [[nodiscard]] size_t size() const { return impl.size(); }
  void unload_all() {
    impl.unload_all();
    impl.storage.clear();
    impl.reset_handles();
  }

private:
  static std::optional<TextureType> load_file(const char *filename,
                                              const char *name) {
    if (!asset_libraries_detail::readable(filename, "TextureLibrary"))
      return std::nullopt;
    TextureType texture = load_texture(filename);
    if (!asset_libraries_detail::texture_loaded(texture)) {
      log_error("TextureLibrary: failed to load '{}' from {}", name, filename);
      return std::nullopt;
    }
    return texture;
  }

  struct TextureLibraryImpl : Library<TextureType> {
    TextureType convert_filename_to_object(const char *,
                                           const char *filename) override {
      return load_texture(filename);
    }
    void unload(TextureType texture) override {
      if (asset_libraries_detail::texture_loaded(texture))
        unload_texture(texture);
    }
  } impl;
};

SINGLETON_FWD(ShaderLibrary)
struct ShaderLibrary {
  SINGLETON(ShaderLibrary)
  using ShaderType = graphics::ShaderType;

  bool load(const char *fragment, const char *name) {
    return load(nullptr, fragment, name);
  }
  bool load(const char *vertex, const char *fragment, const char *name) {
    if (!claim(name))
      return false;
    auto shader = load_files(vertex, fragment, name);
    return store(shader, name);
  }
  bool load_from_memory(const char *vertex_code, const char *fragment_code,
                        const char *name) {
    if (!claim(name))
      return false;
    return store(load_memory(vertex_code, fragment_code, name), name);
  }

  bool reload(const char *fragment, const char *name) {
    return reload(nullptr, fragment, name);
  }
  bool reload(const char *vertex, const char *fragment, const char *name) {
    if (!impl.contains(name))
      return load(vertex, fragment, name);
    return replace(load_files(vertex, fragment, name), name);
  }
  bool reload_from_memory(const char *vertex_code, const char *fragment_code,
                          const char *name) {
    if (!impl.contains(name))
      return load_from_memory(vertex_code, fragment_code, name);
    return replace(load_memory(vertex_code, fragment_code, name), name);
  }

  // Cached until reload; -1 for unknown shader or uniform.
  int get_location(const std::string &name, const std::string &uniform) {
    if (!impl.contains(name)) {
      log_error("ShaderLibrary: no shader named '{}'", name);
      return -1;
    }
    auto &cached = locations[name];
    if (const auto it = cached.find(uniform); it != cached.end())
      return it->second;
    int location = -1;
#ifdef AFTERHOURS_ASSET_LIBRARIES_HAVE_SHADERS
    location = graphics::get_shader_location(impl.get(name), uniform.c_str());
#endif
    cached[uniform] = location;
    return location;
  }

  [[nodiscard]] ShaderType &get(const std::string &name) {
    return impl.get(name);
  }
  [[nodiscard]] const ShaderType &get(const std::string &name) const {
    return impl.get(name);
  }
  using Handle = Library<ShaderType>::Handle;
  [[nodiscard]] Handle intern(const std::string &name) {
    return impl.intern(name);
  }
  [[nodiscard]] ShaderType &get(Handle handle) { return impl.get(handle); }
  [[nodiscard]] bool contains(Handle handle) const {
    return impl.contains(handle);
  }
  [[nodiscard]] bool contains(const std::string &name) const {
    return impl.contains(name);
  }
  [[nodiscard]] size_t size() const { return impl.size(); }
  void unload_all() {
    impl.unload_all();
    impl.storage.clear();
    impl.reset_handles();
    locations.clear();
  }

private:
  std::map<std::string, std::map<std::string, int>> locations;

  bool claim(const char *name) {
    if (!impl.contains(name))
      return true;
    log_warn("ShaderLibrary: '{}' is already loaded; use reload", name);
    return false;
  }
  bool store(std::optional<ShaderType> shader, const char *name) {
    if (!shader)
      return false;
    (void)impl.add(name, *shader);
    return true;
  }
  bool replace(std::optional<ShaderType> shader, const char *name) {
    if (!shader)
      return false;
    impl.unload(impl.get(name));
    impl.storage[name] = *shader;
    locations.erase(name);
    return true;
  }

  static std::optional<ShaderType> accept(ShaderType shader,
                                          const char *name, int failures_before) {
#ifdef AFTERHOURS_ASSET_LIBRARIES_HAVE_SHADERS
    // Missing stage beside a good one still links; collector tells hybrid from requested.
    if (graphics::is_shader_valid(shader) &&
        failure_count() == failures_before)
      return shader;
    log_error("ShaderLibrary: '{}' did not produce the requested shader; "
              "see shader_failures()",
              name);
    graphics::unload_shader(shader);
#else
    (void)shader;
    (void)name;
    (void)failures_before;
#endif
    return std::nullopt;
  }
  static int failure_count() {
    int failures = 0;
    for (const auto &failure : graphics::shader_failures())
      failures += failure.count;
    return failures;
  }
  static std::optional<ShaderType> load_files(const char *vertex,
                                              const char *fragment,
                                              const char *name) {
#ifdef AFTERHOURS_ASSET_LIBRARIES_HAVE_SHADERS
    const int before = failure_count();
    return accept(graphics::load_shader_named(name, vertex, fragment), name,
                  before);
#else
    (void)vertex;
    (void)fragment;
    log_error("@notimplemented ShaderLibrary::load('{}') on this backend "
              "(no graphics API); nothing is stored",
              name);
    return std::nullopt;
#endif
  }
  static std::optional<ShaderType> load_memory(const char *vertex_code,
                                               const char *fragment_code,
                                               const char *name) {
#ifdef AFTERHOURS_ASSET_LIBRARIES_HAVE_SHADERS
    const int before = failure_count();
    return accept(graphics::load_shader_from_memory_named(name, vertex_code,
                                                           fragment_code),
                  name, before);
#else
    (void)vertex_code;
    (void)fragment_code;
    log_error("@notimplemented ShaderLibrary::load_from_memory('{}') on "
              "this backend (no graphics API); nothing is stored",
              name);
    return std::nullopt;
#endif
  }

  struct ShaderLibraryImpl : Library<ShaderType> {
    ShaderType convert_filename_to_object(const char *name,
                                          const char *filename) override {
      return load_files(nullptr, filename, name).value_or(ShaderType{});
    }
    void unload(ShaderType shader) override {
#ifdef AFTERHOURS_ASSET_LIBRARIES_HAVE_SHADERS
      graphics::unload_shader(shader);
#else
      (void)shader;
#endif
    }
  } impl;
};

SINGLETON_FWD(FontLibrary)
struct FontLibrary {
  SINGLETON(FontLibrary)

  bool load(const char *filename, const char *name, int size = 0) {
    if (!claim(name))
      return false;
    return store(load_file(filename, name, size), name);
  }

  bool load_with_codepoints(const char *filename, const char *name,
                            std::vector<int> codepoints, int size = 0) {
    if (!claim(name))
      return false;
    if (codepoints.empty()) {
      log_error("FontLibrary: '{}' was given no codepoints", name);
      return false;
    }
    if (!backend_has_faces(name) ||
        !asset_libraries_detail::readable(filename, "FontLibrary"))
      return false;
    Font font = load_font_from_file_with_codepoints(
        filename, codepoints.data(), static_cast<int>(codepoints.size()), size);
    return store(accept(font, filename, name), name);
  }

  bool reload(const char *filename, const char *name, int size = 0) {
    if (!impl.contains(name))
      return load(filename, name, size);
    auto font = load_file(filename, name, size);
    if (!font)
      return false;
    // Sokol caches faces by path, so the replacement can be the old face.
    if (!font_same_face(impl.get(name), *font))
      impl.unload(impl.get(name));
    impl.storage[name] = *font;
    return true;
  }

  [[nodiscard]] Font &get(const std::string &name) { return impl.get(name); }
  [[nodiscard]] const Font &get(const std::string &name) const {
    return impl.get(name);
  }
  using Handle = Library<Font>::Handle;
  [[nodiscard]] Handle intern(const std::string &name) {
    return impl.intern(name);
  }
  [[nodiscard]] Font &get(Handle handle) { return impl.get(handle); }
  [[nodiscard]] bool contains(Handle handle) const {
    return impl.contains(handle);
  }
  [[nodiscard]] bool contains(const std::string &name) const {
    return impl.contains(name);
  }
  [[nodiscard]] size_t size() const { return impl.size(); }
  void unload_all() {
    // The same face can sit under two names on sokol; unload it once.
    std::vector<Font> done;
    for (const auto &[name, font] : impl.storage) {
      bool seen = false;
      for (const Font &other : done)
        seen = seen || font_same_face(font, other);
      if (!seen) {
        impl.unload(font);
        done.push_back(font);
      }
    }
    impl.storage.clear();
    impl.reset_handles();
  }

private:
  bool claim(const char *name) {
    if (!impl.contains(name))
      return true;
    log_warn("FontLibrary: '{}' is already loaded; use reload", name);
    return false;
  }
  bool store(std::optional<Font> font, const char *name) {
    if (!font)
      return false;
    (void)impl.add(name, *font);
    return true;
  }
  static bool backend_has_faces(const char *name) {
#ifdef AFTER_HOURS_USE_PSX
    log_error("@notimplemented FontLibrary::load('{}') on psx (budget "
              "accounting, no font faces); nothing is stored",
              name);
    return false;
#else
    (void)name;
    return true;
#endif
  }
  static std::optional<Font> accept(Font font, const char *filename,
                                    const char *name) {
    if (is_font_loaded(font))
      return font;
    log_error("FontLibrary: failed to load '{}' from {}", name, filename);
    return std::nullopt;
  }
  static std::optional<Font> load_file(const char *filename, const char *name,
                                       int size) {
    if (!backend_has_faces(name) ||
        !asset_libraries_detail::readable(filename, "FontLibrary"))
      return std::nullopt;
    return accept(load_font_from_file(filename, size), filename, name);
  }

  struct FontLibraryImpl : Library<Font> {
    Font convert_filename_to_object(const char *,
                                    const char *filename) override {
      return load_font_from_file(filename);
    }
    void unload(Font font) override { unload_font(font); }
  } impl;
};

}

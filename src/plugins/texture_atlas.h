#pragma once

// Named texture atlases: a sheet plus a JSON manifest of regions, loaded
// by name and drawn by name. Packing lives in texture_atlas_pack.h and
// tools/texture_atlas/, so a game that only loads sheets does not carry
// the image codec.
//
//   TextureAtlasLibrary::get().load("resources/config/drinks.json", "drinks");
//   TextureAtlasLibrary::get().get("drinks").draw_region("cola", {x, y});
//
// Targets that use this header must compile vendor/yyjson/yyjson.c, as any
// user of json.h must.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../drawing_helpers.h"
#include "../library.h"
#include "../logging.h"
#include "../singleton.h"
#include "../warn_once.h"
#include "json.h"

namespace afterhours {

struct TextureAtlasRegion {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;

  bool operator==(const TextureAtlasRegion &) const = default;

  [[nodiscard]] RectangleType as_rect() const {
    return RectangleType{static_cast<float>(x), static_cast<float>(y),
                         static_cast<float>(w), static_cast<float>(h)};
  }
};

struct TextureAtlasManifest {
  std::string texture;
  // 0 when the file does not declare a sheet size; loading fills them in.
  int width = 0;
  int height = 0;
  std::map<std::string, TextureAtlasRegion> regions;
  std::map<std::string, std::vector<std::string>> groups;
};

namespace texture_atlas_detail {

inline bool fail(std::string_view source, const std::string &what) {
  log_error("texture atlas manifest '{}': {}", source, what);
  return false;
}

inline bool read_int(const Json &object, const char *key, int &out,
                     std::string_view source, const std::string &where) {
  const Json value = object[key];
  if (!value.is_number_integer() || value.get<long long>() < -2147483648LL ||
      value.get<long long>() > 2147483647LL)
    return fail(source, where + " needs an integer '" + key + "'");
  out = value.get<int>();
  return true;
}

inline bool read_region(const Json &object, TextureAtlasRegion &region,
                        std::string_view source, const std::string &name) {
  if (!object.is_object())
    return fail(source, "region '" + name + "' is not an object");
  const std::string where = "region '" + name + "'";
  return read_int(object, "x", region.x, source, where) &&
         read_int(object, "y", region.y, source, where) &&
         read_int(object, "w", region.w, source, where) &&
         read_int(object, "h", region.h, source, where);
}

inline bool valid_region(const TextureAtlasRegion &region, int width,
                         int height, std::string_view source,
                         const std::string &name) {
  if (region.x < 0 || region.y < 0 || region.w <= 0 || region.h <= 0)
    return fail(source, "region '" + name + "' has a negative origin or "
                        "an empty size");
  if (width > 0 && (region.x > width - region.w))
    return fail(source, "region '" + name + "' runs past the sheet width");
  if (height > 0 && (region.y > height - region.h))
    return fail(source, "region '" + name + "' runs past the sheet height");
  return true;
}

} // namespace texture_atlas_detail

// Reads the canonical manifest this repo writes (texture/width/height/
// regions/groups) and the two shapes already on disk in the games:
// toss's lab atlas (atlas + regions, no sheet size) and Chef's grouped
// packer output (meta/groups/frames, where region names keep their .png).
// Any malformed entry fails the whole manifest, because a sheet with one
// region quietly missing draws the wrong sprite instead of complaining.
inline std::optional<TextureAtlasManifest>
parse_texture_atlas_manifest(std::string_view text,
                             std::string_view source = "manifest") {
  using namespace texture_atlas_detail;
  Json root;
  try {
    root = Json::parse(text);
  } catch (const std::exception &error) {
    fail(source, error.what());
    return std::nullopt;
  }
  if (!root.is_object()) {
    fail(source, "root is not an object");
    return std::nullopt;
  }
  const bool has_regions = root.contains("regions");
  const bool has_frames = root.contains("frames");
  if (has_regions == has_frames) {
    fail(source, "needs exactly one of 'regions' or 'frames'");
    return std::nullopt;
  }

  TextureAtlasManifest manifest;
  const Json meta = root["meta"];
  const Json texture =
      root.contains("texture") ? root["texture"]
      : root.contains("atlas") ? root["atlas"]
                               : meta["image"];
  if (!texture.is_null()) {
    if (!texture.is_string() || texture.get<std::string>().empty()) {
      fail(source, "texture name is not a non-empty string");
      return std::nullopt;
    }
    manifest.texture = texture.get<std::string>();
  }
  if (has_frames && meta.is_object() && meta.contains("size")) {
    if (!meta["size"].is_object() ||
        !read_int(meta["size"], "w", manifest.width, source, "meta.size") ||
        !read_int(meta["size"], "h", manifest.height, source, "meta.size"))
      return std::nullopt;
  } else if (root.contains("width") || root.contains("height")) {
    if (!read_int(root, "width", manifest.width, source, "manifest") ||
        !read_int(root, "height", manifest.height, source, "manifest"))
      return std::nullopt;
  }
  if ((manifest.width == 0) != (manifest.height == 0) ||
      manifest.width < 0 || manifest.height < 0) {
    fail(source, "sheet size must be a positive width and height, or absent");
    return std::nullopt;
  }

  const Json entries = has_regions ? root["regions"] : root["frames"];
  if (!entries.is_object() || entries.empty()) {
    fail(source, "no regions");
    return std::nullopt;
  }
  std::map<std::string, std::vector<std::string>> frame_groups;
  for (const auto &[name, entry] : entries.items()) {
    if (name.empty()) {
      fail(source, "a region has an empty name");
      return std::nullopt;
    }
    TextureAtlasRegion region;
    const Json rect = has_frames ? entry["frame"] : entry;
    if (!read_region(rect, region, source, name) ||
        !valid_region(region, manifest.width, manifest.height, source, name))
      return std::nullopt;
    if (!manifest.regions.emplace(name, region).second) {
      fail(source, "region '" + name + "' appears twice");
      return std::nullopt;
    }
    if (has_frames && entry.is_object() && entry.contains("group")) {
      if (!entry["group"].is_string() ||
          entry["group"].get<std::string>().empty()) {
        fail(source, "region '" + name + "' has a bad group");
        return std::nullopt;
      }
      frame_groups[entry["group"].get<std::string>()].push_back(name);
    }
  }

  if (!root.contains("groups")) {
    manifest.groups = std::move(frame_groups);
    return manifest;
  }
  const Json groups = root["groups"];
  if (!groups.is_object()) {
    fail(source, "'groups' is not an object");
    return std::nullopt;
  }
  for (const auto &[group, names] : groups.items()) {
    if (group.empty() || !names.is_array() || names.empty()) {
      fail(source, "group '" + group + "' is not a non-empty array");
      return std::nullopt;
    }
    if (manifest.groups.contains(group)) {
      fail(source, "group '" + group + "' appears twice");
      return std::nullopt;
    }
    std::vector<std::string> members;
    for (const Json &name : names.array_values()) {
      if (!name.is_string() ||
          !manifest.regions.contains(name.get<std::string>())) {
        fail(source, "group '" + group + "' names a region that is not "
                     "in the sheet");
        return std::nullopt;
      }
      if (std::find(members.begin(), members.end(), name.get<std::string>()) !=
          members.end()) {
        fail(source, "group '" + group + "' lists '" +
                         name.get<std::string>() + "' twice");
        return std::nullopt;
      }
      members.push_back(name.get<std::string>());
    }
    manifest.groups.emplace(group, std::move(members));
  }
  return manifest;
}

inline std::string
texture_atlas_manifest_json(const TextureAtlasManifest &manifest) {
  Json root;
  root["texture"] = manifest.texture;
  root["width"] = manifest.width;
  root["height"] = manifest.height;
  Json regions;
  for (const auto &[name, region] : manifest.regions) {
    Json entry;
    entry["x"] = region.x;
    entry["y"] = region.y;
    entry["w"] = region.w;
    entry["h"] = region.h;
    regions[name] = entry;
  }
  root["regions"] = regions;
  if (!manifest.groups.empty()) {
    Json groups;
    for (const auto &[group, names] : manifest.groups) {
      Json members;
      for (const std::string &name : names)
        members.push_back(name);
      groups[group] = members;
    }
    root["groups"] = groups;
  }
  return root.dump(2) + "\n";
}

namespace texture_atlas_detail {
inline bool texture_loaded(TextureType texture) {
  OwnedTexture probe(texture);
  const bool valid = probe.valid();
  (void)probe.release();
  return valid && texture.width > 0 && texture.height > 0;
}
} // namespace texture_atlas_detail

struct TextureAtlas {
  TextureType texture{};
  TextureAtlasManifest manifest;

  [[nodiscard]] bool contains(const std::string &name) const {
    return manifest.regions.contains(name);
  }
  [[nodiscard]] int width() const { return manifest.width; }
  [[nodiscard]] int height() const { return manifest.height; }

  [[nodiscard]] const TextureAtlasRegion *
  find_region(const std::string &name) const {
    const auto it = manifest.regions.find(name);
    return it == manifest.regions.end() ? nullptr : &it->second;
  }

  // Throws on a missing name, as Library::get does. Use find_region to ask.
  [[nodiscard]] const TextureAtlasRegion &
  get_region(const std::string &name) const {
    const TextureAtlasRegion *region = find_region(name);
    if (!region) {
      log_error("TextureAtlas: no region named '{}'", name);
      throw std::out_of_range("TextureAtlas: unknown region " + name);
    }
    return *region;
  }

  [[nodiscard]] const std::vector<std::string> &
  group(const std::string &name) const {
    const auto it = manifest.groups.find(name);
    if (it == manifest.groups.end()) {
      log_error("TextureAtlas: no group named '{}'", name);
      throw std::out_of_range("TextureAtlas: unknown group " + name);
    }
    return it->second;
  }

  bool draw_region(const std::string &name, RectangleType dest,
                   Color tint = Color{255, 255, 255, 255}) const {
    const TextureAtlasRegion *region = find_region(name);
    if (!region) {
      warn_once(name, "TextureAtlas: no region named '{}'; nothing is drawn",
                name);
      return false;
    }
    draw_texture_pro(texture, region->as_rect(), dest, Vector2Type{0.f, 0.f},
                     0.f, tint);
    return true;
  }

  bool draw_region(const std::string &name, Vector2Type position,
                   float scale = 1.f,
                   Color tint = Color{255, 255, 255, 255}) const {
    const TextureAtlasRegion *region = find_region(name);
    if (!region) {
      warn_once(name, "TextureAtlas: no region named '{}'; nothing is drawn",
                name);
      return false;
    }
    return draw_region(
        name,
        RectangleType{position.x, position.y,
                      static_cast<float>(region->w) * scale,
                      static_cast<float>(region->h) * scale},
        tint);
  }
};

// The texture path defaults to the manifest's own name, resolved against
// the manifest's folder, so a sheet in images/ beside a manifest in
// config/ works when the manifest says ../images/sheet.png. A declared
// size that disagrees with the sheet is a stale manifest and fails. The
// none backend loads no texture, so this fails there too; parse the
// manifest directly when only the regions matter.
inline std::optional<TextureAtlas>
load_texture_atlas(const std::filesystem::path &manifest_path,
                   const std::filesystem::path &texture_path = {}) {
  std::ifstream in(manifest_path);
  if (!in) {
    log_error("TextureAtlas: cannot open manifest '{}'",
              manifest_path.string());
    return std::nullopt;
  }
  const std::string text(std::istreambuf_iterator<char>(in), {});
  auto manifest =
      parse_texture_atlas_manifest(text, manifest_path.string());
  if (!manifest)
    return std::nullopt;

  const std::filesystem::path sheet =
      !texture_path.empty()
          ? texture_path
          : manifest_path.parent_path() / manifest->texture;
  if (sheet.empty() || (texture_path.empty() && manifest->texture.empty())) {
    log_error("TextureAtlas: manifest '{}' names no texture and no texture "
              "path was given",
              manifest_path.string());
    return std::nullopt;
  }
  TextureType texture = load_texture(sheet.string().c_str());
  if (!texture_atlas_detail::texture_loaded(texture)) {
    log_error("TextureAtlas: failed to load sheet '{}'", sheet.string());
    return std::nullopt;
  }
  const int sheet_width = static_cast<int>(texture.width);
  const int sheet_height = static_cast<int>(texture.height);
  const bool size_matches =
      (manifest->width == 0 || manifest->width == sheet_width) &&
      (manifest->height == 0 || manifest->height == sheet_height);
  bool regions_fit = true;
  for (const auto &[name, region] : manifest->regions)
    regions_fit = regions_fit &&
                  texture_atlas_detail::valid_region(
                      region, sheet_width, sheet_height,
                      manifest_path.string(), name);
  if (!size_matches || !regions_fit) {
    if (!size_matches)
      log_error("TextureAtlas: manifest '{}' says {}x{} but sheet '{}' is "
                "{}x{}; repack it",
                manifest_path.string(), manifest->width, manifest->height,
                sheet.string(), sheet_width, sheet_height);
    unload_texture(texture);
    return std::nullopt;
  }
  manifest->width = sheet_width;
  manifest->height = sheet_height;
  return TextureAtlas{texture, std::move(*manifest)};
}

SINGLETON_FWD(TextureAtlasLibrary)
struct TextureAtlasLibrary {
  SINGLETON(TextureAtlasLibrary)

  // False, with nothing stored, when the manifest or sheet does not load
  // or the name is taken, following ModelLibrary.
  bool load(const char *manifest_path, const char *name) {
    return load_files(manifest_path, {}, name);
  }
  bool load(const char *manifest_path, const char *texture_path,
            const char *name) {
    return load_files(manifest_path, texture_path, name);
  }

  [[nodiscard]] TextureAtlas &get(const std::string &name) {
    return impl.get(name);
  }
  [[nodiscard]] const TextureAtlas &get(const std::string &name) const {
    return impl.get(name);
  }
  [[nodiscard]] bool contains(const std::string &name) const {
    return impl.contains(name);
  }
  using Handle = Library<TextureAtlas>::Handle;
  [[nodiscard]] Handle intern(const std::string &name) {
    return impl.intern(name);
  }
  [[nodiscard]] TextureAtlas &get(Handle handle) { return impl.get(handle); }
  [[nodiscard]] bool contains(Handle handle) const {
    return impl.contains(handle);
  }
  [[nodiscard]] size_t size() const { return impl.size(); }

  void unload_all() {
    impl.unload_all();
    impl.storage.clear();
    impl.reset_handles();
  }

private:
  bool load_files(const char *manifest_path,
                  const std::filesystem::path &texture_path,
                  const char *name) {
    if (impl.contains(name)) {
      log_warn("TextureAtlasLibrary: '{}' is already loaded, ignoring {}",
               name, manifest_path);
      return false;
    }
    auto atlas = load_texture_atlas(manifest_path, texture_path);
    if (!atlas)
      return false;
    (void)impl.add(name, *atlas);
    return true;
  }

  struct TextureAtlasLibraryImpl : Library<TextureAtlas> {
    TextureAtlas convert_filename_to_object(const char *,
                                             const char *filename) override {
      return load_texture_atlas(filename).value_or(TextureAtlas{});
    }
    void unload(TextureAtlas atlas) override {
      if (texture_atlas_detail::texture_loaded(atlas.texture))
        unload_texture(atlas.texture);
    }
  } impl;
};

} // namespace afterhours

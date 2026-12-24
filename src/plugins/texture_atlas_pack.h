#pragma once

// Apart from texture_atlas.h so loading doesn't drag in the image codec.

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "../image.h"
#include "impostor_atlas.h"
#include "texture_atlas.h"

namespace afterhours {

struct TextureAtlasSprite {
  std::string name;
  std::string group;
  Image image;
};

struct TextureAtlasPackOptions {
  int max_size = 2048;
  // Two keeps bilinear filtering from sampling the sprite next door.
  int padding = 2;
};

struct PackedTextureAtlas {
  Image image;
  TextureAtlasManifest manifest;
};

inline std::optional<PackedTextureAtlas>
pack_texture_atlas(const std::vector<TextureAtlasSprite> &sprites,
                   TextureAtlasPackOptions options = {}) {
  if (sprites.empty()) {
    log_error("pack_texture_atlas: no sprites");
    return std::nullopt;
  }
  std::set<std::string> names;
  std::vector<impostor_atlas::AtlasItem> items;
  for (const TextureAtlasSprite &sprite : sprites) {
    if (sprite.name.empty() || !names.insert(sprite.name).second) {
      log_error("pack_texture_atlas: sprite name '{}' is empty or repeated; "
                "rename one of the files",
                sprite.name);
      return std::nullopt;
    }
    if (!image_valid(sprite.image)) {
      log_error("pack_texture_atlas: sprite '{}' has no pixels", sprite.name);
      return std::nullopt;
    }
    items.push_back({sprite.name, sprite.image.width, sprite.image.height});
  }
  const auto layout = impostor_atlas::pack(items, options.max_size,
                                           options.max_size, options.padding);
  if (!layout) {
    log_error("pack_texture_atlas: {} sprites do not fit a {}x{} sheet with "
              "{}px padding; raise the size or split the folder",
              sprites.size(), options.max_size, options.max_size,
              options.padding);
    return std::nullopt;
  }

  auto sheet = make_image(layout->width, layout->height, Color{0, 0, 0, 0});
  if (!sheet)
    return std::nullopt;
  PackedTextureAtlas packed;
  packed.manifest.width = layout->width;
  packed.manifest.height = layout->height;
  for (size_t i = 0; i < sprites.size(); i++) {
    const impostor_atlas::AtlasPlacement &placement = layout->placements[i];
    const Image &sprite = sprites[i].image;
    // Exact texels, not a blend: half-transparent pixels must survive.
    for (int y = 0; y < sprite.height; y++)
      std::memcpy(sheet->rgba.data() +
                      (static_cast<size_t>(placement.y + y) *
                           static_cast<size_t>(sheet->width) +
                       static_cast<size_t>(placement.x)) *
                          4,
                  sprite.rgba.data() + static_cast<size_t>(y) *
                                           static_cast<size_t>(sprite.width) *
                                           4,
                  static_cast<size_t>(sprite.width) * 4);
    packed.manifest.regions[sprites[i].name] = {
        placement.x, placement.y, placement.width, placement.height};
    if (!sprites[i].group.empty())
      packed.manifest.groups[sprites[i].group].push_back(sprites[i].name);
  }
  for (auto &[group, members] : packed.manifest.groups)
    std::sort(members.begin(), members.end());
  packed.image = std::move(*sheet);
  return packed;
}

// Stems are region names, subfolders are groups, loose files stay ungrouped.
inline std::optional<std::vector<TextureAtlasSprite>>
load_texture_atlas_folder(const std::filesystem::path &folder) {
  std::error_code error;
  if (!std::filesystem::is_directory(folder, error)) {
    log_error("pack_texture_atlas: '{}' is not a folder", folder.string());
    return std::nullopt;
  }
  std::vector<std::filesystem::path> paths;
  for (const auto &entry : std::filesystem::recursive_directory_iterator(
           folder, std::filesystem::directory_options::skip_permission_denied,
           error)) {
    std::string extension = entry.path().extension().string();
    for (char &c : extension)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (entry.is_regular_file(error) && extension == ".png")
      paths.push_back(entry.path());
  }
  std::sort(paths.begin(), paths.end());
  if (paths.empty()) {
    log_error("pack_texture_atlas: no PNGs under '{}'", folder.string());
    return std::nullopt;
  }
  std::vector<TextureAtlasSprite> sprites;
  for (const std::filesystem::path &path : paths) {
    auto image = load_image(path);
    if (!image) {
      log_error("pack_texture_atlas: cannot decode '{}'", path.string());
      return std::nullopt;
    }
    const std::filesystem::path parent =
        std::filesystem::relative(path.parent_path(), folder, error);
    sprites.push_back({path.stem().string(),
                       parent == "." ? "" : parent.generic_string(),
                       std::move(*image)});
  }
  return sprites;
}

// Texture name is relative to the manifest, so images/ + config/ just works.
inline bool write_texture_atlas(const PackedTextureAtlas &packed,
                                const std::filesystem::path &png_path,
                                const std::filesystem::path &manifest_path) {
  std::error_code error;
  for (const std::filesystem::path &path : {png_path, manifest_path})
    if (!path.parent_path().empty())
      std::filesystem::create_directories(path.parent_path(), error);
  if (!export_image(packed.image, png_path)) {
    log_error("pack_texture_atlas: cannot write '{}'", png_path.string());
    return false;
  }
  TextureAtlasManifest manifest = packed.manifest;
  const std::filesystem::path relative = std::filesystem::relative(
      std::filesystem::weakly_canonical(png_path),
      std::filesystem::weakly_canonical(
          manifest_path.parent_path().empty() ? std::filesystem::path(".")
                                              : manifest_path.parent_path()),
      error);
  manifest.texture =
      error ? png_path.generic_string() : relative.generic_string();
  std::ofstream out(manifest_path);
  out << texture_atlas_manifest_json(manifest);
  if (!out) {
    log_error("pack_texture_atlas: cannot write '{}'",
              manifest_path.string());
    return false;
  }
  return true;
}

}

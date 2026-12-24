#pragma once

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../font_coverage.h"
#include "../font_helper.h"
#include "../image.h"
#include "asset_pack.h"
#include "audio_helpers.h"

// Music is excluded: streamed bytes have different ownership.
namespace afterhours {

enum class AssetDecodeStatus {
  Ok,
  Missing,     // no such key, or the pack couldn't produce its bytes
  Corrupt,     // bytes arrived and no decoder would take them
  Unsupported, // this backend has nowhere to put that kind of asset
};

template <typename T> struct PackedAsset {
  AssetDecodeStatus status = AssetDecodeStatus::Missing;
  std::optional<T> asset;

  [[nodiscard]] bool ok() const {
    return status == AssetDecodeStatus::Ok && asset.has_value();
  }
  explicit operator bool() const { return ok(); }
};

namespace asset_decode_detail {

inline std::optional<std::vector<std::uint8_t>>
entry(const AssetReader &pack, std::string_view key,
      AssetDecodeStatus &status) {
  if (!pack.contains(key)) {
    status = AssetDecodeStatus::Missing;
    return std::nullopt;
  }
  auto bytes = pack.read(key);
  if (!bytes) {
    status = AssetDecodeStatus::Missing;
    return std::nullopt;
  }
  if (bytes->empty()) {
    status = AssetDecodeStatus::Corrupt;
    return std::nullopt;
  }
  status = AssetDecodeStatus::Ok;
  return bytes;
}

template <typename T> PackedAsset<T> failed(AssetDecodeStatus status) {
  return {status, std::nullopt};
}
template <typename T> PackedAsset<T> loaded(T asset) {
  return {AssetDecodeStatus::Ok, std::move(asset)};
}

inline std::string extension(std::string_view key) {
  const size_t slash = key.find_last_of("/\\");
  const size_t dot = key.find_last_of('.');
  if (dot == std::string_view::npos ||
      (slash != std::string_view::npos && dot < slash))
    return {};
  std::string ext(key.substr(dot));
  for (char &c : ext)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  return ext;
}

inline bool starts_with(const std::vector<std::uint8_t> &bytes,
                        const char *magic, size_t at = 0) {
  const size_t n = std::strlen(magic);
  return bytes.size() >= at + n &&
         std::memcmp(bytes.data() + at, magic, n) == 0;
}

inline std::string audio_type(std::string_view key,
                              const std::vector<std::uint8_t> &bytes) {
  if (starts_with(bytes, "RIFF") && starts_with(bytes, "WAVE", 8))
    return ".wav";
  if (starts_with(bytes, "OggS"))
    return ".ogg";
  if (starts_with(bytes, "fLaC"))
    return ".flac";
  if (starts_with(bytes, "qoaf"))
    return ".qoa";
  if (starts_with(bytes, "ID3") ||
      (bytes.size() >= 2 && bytes[0] == 0xff && (bytes[1] & 0xe0) == 0xe0))
    return ".mp3";
  const std::string ext = extension(key);
  for (const char *known : {".wav", ".ogg", ".mp3", ".flac", ".qoa", ".xm",
                            ".mod"})
    if (ext == known)
      return ext;
  return {};
}

inline bool looks_like_font(const std::vector<std::uint8_t> &bytes) {
  if (bytes.size() < 12)
    return false;
  const bool magic = starts_with(bytes, "OTTO") ||
                     starts_with(bytes, "true") ||
                     starts_with(bytes, "typ1") ||
                     (bytes[0] == 0 && bytes[1] == 1 && bytes[2] == 0 &&
                      bytes[3] == 0);
  if (!magic)
    return false;
  // Magic alone accepts a truncated face; require a cmap.
  font_coverage::Ranges ranges;
  return font_coverage::parse_cmap(bytes.data(), bytes.size(), ranges) &&
         !ranges.empty();
}

} // namespace asset_decode_detail

inline PackedAsset<Image> load_image_from_pack(const AssetReader &pack,
                                               std::string_view key,
                                               ImageLimits limits = {}) {
  AssetDecodeStatus status{};
  auto bytes = asset_decode_detail::entry(pack, key, status);
  if (!bytes)
    return asset_decode_detail::failed<Image>(status);
  auto image = decode_image(*bytes, limits);
  return image ? asset_decode_detail::loaded(std::move(*image))
               : asset_decode_detail::failed<Image>(
                     AssetDecodeStatus::Corrupt);
}

inline PackedAsset<OwnedTexture>
load_texture_from_pack(const AssetReader &pack, std::string_view key,
                       int filter = TEXTURE_FILTER_BILINEAR,
                       ImageLimits limits = {}) {
  auto image = load_image_from_pack(pack, key, limits);
  if (!image)
    return asset_decode_detail::failed<OwnedTexture>(image.status);
#if defined(AFTER_HOURS_USE_NONE)
  (void)filter;
  return asset_decode_detail::failed<OwnedTexture>(
      AssetDecodeStatus::Unsupported);
#else
  OwnedTexture texture = texture_from_image(*image.asset, filter);
  return texture.valid()
             ? asset_decode_detail::loaded(std::move(texture))
             : asset_decode_detail::failed<OwnedTexture>(
                   AssetDecodeStatus::Unsupported);
#endif
}

// Caller unloads; size 0 is the backend default, sokol ignores it.
inline PackedAsset<Font> load_font_from_pack(const AssetReader &pack,
                                             std::string_view key,
                                             int size = 0) {
  AssetDecodeStatus status{};
  auto bytes = asset_decode_detail::entry(pack, key, status);
  if (!bytes)
    return asset_decode_detail::failed<Font>(status);
  if (!asset_decode_detail::looks_like_font(*bytes))
    return asset_decode_detail::failed<Font>(AssetDecodeStatus::Corrupt);
#if defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
  (void)size;
  return asset_decode_detail::failed<Font>(AssetDecodeStatus::Unsupported);
#else
  const std::string name(key);
  Font font = load_font_from_memory(bytes->data(),
                                    static_cast<int>(bytes->size()),
                                    name.c_str(), size);
  return is_font_loaded(font)
             ? asset_decode_detail::loaded(font)
             : asset_decode_detail::failed<Font>(
                   AssetDecodeStatus::Corrupt);
#endif
}

inline PackedAsset<WaveType> load_wave_from_pack(const AssetReader &pack,
                                                 std::string_view key) {
  AssetDecodeStatus status{};
  auto bytes = asset_decode_detail::entry(pack, key, status);
  if (!bytes)
    return asset_decode_detail::failed<WaveType>(status);
  const std::string type = asset_decode_detail::audio_type(key, *bytes);
  if (type.empty())
    return asset_decode_detail::failed<WaveType>(AssetDecodeStatus::Corrupt);
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_SOKOL)
  return asset_decode_detail::failed<WaveType>(
      AssetDecodeStatus::Unsupported);
#else
  WaveType wave = ::afterhours::LoadWaveFromMemory(type.c_str(), *bytes);
  if (!::afterhours::IsWaveValid(wave)) {
#if defined(AFTER_HOURS_SOKOL)
    if (type == ".flac" || type == ".qoa" || type == ".xm" || type == ".mod")
      return asset_decode_detail::failed<WaveType>(
          AssetDecodeStatus::Unsupported);
#endif
    return asset_decode_detail::failed<WaveType>(AssetDecodeStatus::Corrupt);
  }
  return asset_decode_detail::loaded(std::move(wave));
#endif
}

// Caller unloads; no audio device is Unsupported, not Corrupt.
inline PackedAsset<SoundType> load_sound_from_pack(const AssetReader &pack,
                                                   std::string_view key) {
  auto wave = load_wave_from_pack(pack, key);
  if (!wave)
    return asset_decode_detail::failed<SoundType>(wave.status);
  SoundType sound = ::afterhours::LoadSoundFromWave(*wave.asset);
  ::afterhours::UnloadWave(*wave.asset);
  return ::afterhours::IsSoundValid(sound)
             ? asset_decode_detail::loaded(sound)
             : asset_decode_detail::failed<SoundType>(
                   AssetDecodeStatus::Unsupported);
}

} // namespace afterhours

#pragma once

namespace afterhours {

// Values match the TEXTURE_FILTER_* / TEXTURE_WRAP_* ints.
enum class TextureFilter : int { Point = 0, Bilinear = 1, Trilinear = 2 };
enum class TextureWrap : int { Repeat = 0, Clamp = 1, MirrorRepeat = 2 };

// Legacy loaders keep each backend's old defaults; options are opt-in.
struct TextureOptions {
  bool mipmaps = true;
  TextureFilter filter = TextureFilter::Bilinear;
  TextureWrap wrap = TextureWrap::Clamp;

  static TextureOptions live_field() {
    return TextureOptions{false, TextureFilter::Bilinear, TextureWrap::Clamp};
  }
  bool operator==(const TextureOptions &) const = default;
};

namespace texture_option_detail {
// Trilinear without mips becomes bilinear; GL samples incomplete black.
inline TextureOptions resolved(TextureOptions options) {
  if (!options.mipmaps && options.filter == TextureFilter::Trilinear)
    options.filter = TextureFilter::Bilinear;
  return options;
}
} // namespace texture_option_detail

} // namespace afterhours

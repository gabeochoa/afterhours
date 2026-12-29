#pragma once

// What a texture is for, said at creation.
//
// Every sokol texture used to get a full mip chain on creation and again on
// every update, including a low-resolution backdrop field the window only
// ever stretches: 0.10 ms of frame CPU for the cheapest scene and 0.65 ms
// for the flock, sixty times a second, most of it mips nobody samples.
// There was no way to say a texture never minifies, and no way to say what
// filter or wrap it wanted without a second call that threw the first
// sampler away.
//
// Options are remembered -- on the sokol handle, and by texture id on
// raylib, whose handle is raylib's own struct -- so an update honours them
// instead of rediscovering a default. Trilinear without mips resolves to
// bilinear, because an incomplete texture is not a degraded one: GL samples
// it black. texture_options() answers what was actually kept.
//
// The old loaders load trilinear with a chain on both GPU backends.
// Asking for options is how a caller says otherwise, and TextureOptions{}
// is the mipped, bilinear, clamped texture most content wants.

#include "texture_sampling.h"

namespace afterhours {

// The values are the TEXTURE_FILTER_* / TEXTURE_WRAP_* constants every
// backend already spells, so an int a caller holds still means the same.
enum class TextureFilter : int { Point = 0, Bilinear = 1, Trilinear = 2 };
enum class TextureWrap : int { Repeat = 0, Clamp = 1, MirrorRepeat = 2 };

struct TextureOptions {
  bool mipmaps = true;
  TextureFilter filter = TextureFilter::Bilinear;
  TextureWrap wrap = TextureWrap::Clamp;
  int anisotropy = 1; // 1 is off; above that needs mips and trilinear

  // A field drawn at or above its own size, rewritten every frame.
  static TextureOptions live_field() {
    return TextureOptions{false, TextureFilter::Bilinear, TextureWrap::Clamp};
  }
  bool operator==(const TextureOptions &) const = default;
};

namespace texture_option_detail {
inline TextureOptions resolved(TextureOptions options) {
  options.anisotropy = sampling::clamp_anisotropy(options.anisotropy);
  if (options.anisotropy > 1)
    options.filter = TextureFilter::Trilinear;
  if (!options.mipmaps && options.filter == TextureFilter::Trilinear) {
    // No chain to sample between, so neither setting can be honoured.
    options.filter = TextureFilter::Bilinear;
    options.anisotropy = 1;
  }
  return options;
}
} // namespace texture_option_detail

} // namespace afterhours

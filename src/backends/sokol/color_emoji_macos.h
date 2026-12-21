#pragma once

// The macOS colour-emoji provider: CoreText rasterises one cluster with
// the system colour face, and color_glyph.h keeps it in an RGBA atlas.
//
// Included by capture_impl.h, the sokol implementation unit, which is
// the one translation unit a sokol game already compiles as
// Objective-C++ and links frameworks into. That is also why the provider
// is installed rather than called by name from the font helper: a unit
// that only measures text against fontstash, with no implementation unit
// behind it, must not gain a CoreText link or an undefined symbol, and
// with no provider it keeps the replacement glyph it always had.
//
// A macOS sokol game links CoreText beside Cocoa and Metal for this.

#if defined(__APPLE__)

#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../../color_glyph.h"

namespace afterhours::color_glyph::macos_detail {

template <typename T> struct Released {
  T ref = nullptr;
  explicit Released(T r) : ref(r) {}
  ~Released() {
    if (ref)
      CFRelease(ref);
  }
  Released(const Released &) = delete;
  Released &operator=(const Released &) = delete;
  explicit operator bool() const { return ref != nullptr; }
};

// CoreText never says no. A cluster no installed face covers comes back
// in LastResort, the boxed codepoint, which is a different app's idea of
// a replacement glyph drawn in black whatever the background is. Refuse
// it here so the library's own replacement, in the text colour and at
// the text face's advance, is what a reader sees.
inline bool line_is_real(CTLineRef line) {
  CFArrayRef runs = CTLineGetGlyphRuns(line);
  if (!runs || CFArrayGetCount(runs) == 0)
    return false;
  for (CFIndex i = 0; i < CFArrayGetCount(runs); i++) {
    const auto *run =
        static_cast<CTRunRef>(CFArrayGetValueAtIndex(runs, i));
    const CFIndex count = CTRunGetGlyphCount(run);
    if (count <= 0)
      return false;
    std::vector<CGGlyph> glyphs(static_cast<std::size_t>(count));
    CTRunGetGlyphs(run, CFRangeMake(0, count), glyphs.data());
    if (std::any_of(glyphs.begin(), glyphs.end(),
                    [](CGGlyph g) { return g == 0; }))
      return false;
    CFDictionaryRef attributes = CTRunGetAttributes(run);
    const auto *font = attributes ? static_cast<CTFontRef>(CFDictionaryGetValue(
                                        attributes, kCTFontAttributeName))
                                  : nullptr;
    if (!font)
      return false;
    Released<CFStringRef> name(CTFontCopyPostScriptName(font));
    if (name && CFStringCompare(name.ref, CFSTR("LastResort"), 0) ==
                    kCFCompareEqualTo)
      return false;
  }
  return true;
}

inline std::optional<Raster> rasterise(std::string_view cluster, float em) {
  Released<CFStringRef> text(CFStringCreateWithBytes(
      nullptr, reinterpret_cast<const UInt8 *>(cluster.data()),
      static_cast<CFIndex>(cluster.size()), kCFStringEncodingUTF8, false));
  // The colour face by name, and CoreText's own substitution and
  // shaping inside the cluster, so a keycap or a ZWJ profession comes
  // back as the one glyph the system would draw.
  Released<CTFontRef> font(
      CTFontCreateWithName(CFSTR("AppleColorEmoji"), em, nullptr));
  if (!text || !font)
    return std::nullopt;
  const void *keys[] = {kCTFontAttributeName};
  const void *values[] = {font.ref};
  Released<CFDictionaryRef> attributes(CFDictionaryCreate(
      nullptr, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks));
  Released<CFAttributedStringRef> attributed(
      CFAttributedStringCreate(nullptr, text.ref, attributes.ref));
  if (!attributed)
    return std::nullopt;
  Released<CTLineRef> line(CTLineCreateWithAttributedString(attributed.ref));
  if (!line || !line_is_real(line.ref))
    return std::nullopt;

  CGFloat ascent = 0, descent = 0, leading = 0;
  const double advance =
      CTLineGetTypographicBounds(line.ref, &ascent, &descent, &leading);
  const CGRect image = CTLineGetImageBounds(line.ref, nullptr);
  if (!(advance > 0) || CGRectIsEmpty(image) || CGRectIsInfinite(image))
    return std::nullopt;

  // Image bounds are against the pen on the baseline, y up. One
  // transparent pixel all round, so bilinear filtering at the edge reads
  // transparency rather than the next glyph in the atlas.
  constexpr double pad = 1.0;
  const double x0 = std::floor(image.origin.x) - pad;
  const double y0 = std::floor(image.origin.y) - pad;
  const double x1 = std::ceil(image.origin.x + image.size.width) + pad;
  const double y1 = std::ceil(image.origin.y + image.size.height) + pad;
  Raster raster;
  raster.width = static_cast<int>(x1 - x0);
  raster.height = static_cast<int>(y1 - y0);
  raster.advance = static_cast<float>(advance);
  raster.left = static_cast<float>(x0);
  // Top edge below the baseline, so a glyph sitting on the line is
  // negative. The backend draws y down and should not have to know that
  // CoreText does not.
  raster.top = static_cast<float>(-y1);
  raster.rgba.assign(static_cast<std::size_t>(raster.width) *
                         static_cast<std::size_t>(raster.height) * 4,
                     0);

  Released<CGColorSpaceRef> space(CGColorSpaceCreateDeviceRGB());
  Released<CGContextRef> context(CGBitmapContextCreate(
      raster.rgba.data(), static_cast<std::size_t>(raster.width),
      static_cast<std::size_t>(raster.height), 8,
      static_cast<std::size_t>(raster.width) * 4, space.ref,
      kCGImageAlphaPremultipliedLast));
  if (!context)
    return std::nullopt;
  // A bitmap context's first byte is its top-left and its coordinates
  // run y up from the bottom, so the pen goes at the offset that puts
  // the bounds computed above inside the image and the rows come out
  // top first, which is what a texture upload wants.
  CGContextSetTextPosition(context.ref, static_cast<CGFloat>(-x0),
                           static_cast<CGFloat>(-y0));
  CTLineDraw(line.ref, context.ref);
  CGContextFlush(context.ref);

  // The context premultiplies and the backend blends straight alpha.
  // Left alone, every soft edge would be darkened twice.
  for (std::size_t i = 0; i + 3 < raster.rgba.size(); i += 4) {
    const std::uint8_t a = raster.rgba[i + 3];
    if (a == 0 || a == 255)
      continue;
    for (int c = 0; c < 3; c++)
      raster.rgba[i + static_cast<std::size_t>(c)] =
          static_cast<std::uint8_t>(std::min(
              255, (static_cast<int>(raster.rgba[i + static_cast<std::size_t>(c)]) *
                        255 +
                    a / 2) /
                       a));
  }
  return raster;
}

struct Install {
  Install() { set_provider(rasterise); }
};
inline const Install installed{};

} // namespace afterhours::color_glyph::macos_detail

#endif // __APPLE__

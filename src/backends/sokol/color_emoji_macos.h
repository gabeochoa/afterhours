#pragma once

// Installed by the sokol implementation unit so measuring-only units gain no CoreText link.
#if defined(__APPLE__)

#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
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

// CoreText substitutes LastResort instead of refusing; refuse it here so the library replacement wins.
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
  CGContextSetTextPosition(context.ref, static_cast<CGFloat>(-x0),
                           static_cast<CGFloat>(-y0));
  CTLineDraw(line.ref, context.ref);
  CGContextFlush(context.ref);

  // CoreText premultiplies; the backend blends straight alpha.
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

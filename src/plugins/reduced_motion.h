#pragma once

#include "os_queries.h"

namespace afterhours {
namespace os {

inline std::optional<bool> reduced_motion_known() {
#if defined(__APPLE__)
  return detail::mac_workspace_bool("accessibilityDisplayShouldReduceMotion");
#elif defined(_WIN32)
  const auto animation = detail::win_spi_bool(0x1042) /* SPI_GETCLIENTAREAANIMATION */;
  return animation ? std::optional<bool>(!*animation) : std::nullopt;
#elif defined(__linux__)
  const auto animation =
      detail::gsettings_bool("org.gnome.desktop.interface enable-animations");
  return animation ? std::optional<bool>(!*animation) : std::nullopt;
#else
  return std::nullopt;
#endif
}
inline bool reduced_motion_enabled() {
  return reduced_motion_known().value_or(false);
}

inline std::optional<bool> reduce_transparency_known() {
#if defined(__APPLE__)
  return detail::mac_workspace_bool(
      "accessibilityDisplayShouldReduceTransparency");
#elif defined(_WIN32)
  const auto enabled = detail::win_personalize(L"EnableTransparency");
  return enabled ? std::optional<bool>(*enabled == 0) : std::nullopt;
#else
  return std::nullopt; // GNOME has no such key; do not invent one
#endif
}
inline bool reduce_transparency_enabled() {
  return reduce_transparency_known().value_or(false);
}

inline std::optional<bool> increase_contrast_known() {
#if defined(__APPLE__)
  return detail::mac_workspace_bool(
      "accessibilityDisplayShouldIncreaseContrast");
#elif defined(_WIN32)
  struct HighContrast {
    unsigned size;
    unsigned flags;
    wchar_t *scheme;
  } hc{sizeof(HighContrast), 0, nullptr};
  return SystemParametersInfoW(0x0042 /* SPI_GETHIGHCONTRAST */, sizeof(hc), &hc, 0)
             ? std::optional<bool>((hc.flags & 0x1) != 0)
             : std::nullopt;
#elif defined(__linux__)
  return detail::gsettings_bool(
      "org.gnome.desktop.a11y.interface high-contrast");
#else
  return std::nullopt;
#endif
}
inline bool increase_contrast_enabled() {
  return increase_contrast_known().value_or(false);
}

struct Accessibility {
  std::optional<bool> reduced_motion;
  std::optional<bool> reduce_transparency;
  std::optional<bool> increase_contrast;
  bool operator==(const Accessibility &) const = default;
};

inline Accessibility accessibility() {
  return {reduced_motion_known(), reduce_transparency_known(),
          increase_contrast_known()};
}

inline bool refresh_accessibility_on_focus(bool focused, bool &was_focused,
                                           Accessibility &cache) {
  const bool gained = focused && !was_focused;
  was_focused = focused;
  if (!gained)
    return false;
  Accessibility now = accessibility();
  const bool changed = now != cache;
  cache = now;
  return changed;
}

} // namespace os
} // namespace afterhours

#pragma once

// The OS accessibility display settings, for seeding an app's own options
// on first run and re-reading them when the window comes back. Read-only
// and safe to call before any window exists; nothing is cached.
//
// macOS reads NSWorkspace through the Objective-C runtime C API, following
// gestures_macos.h: header-only, so no .mm is forced on consumers. Windows
// asks SystemParametersInfo and the Personalize registry key. Linux reads
// GNOME's documented keys through gsettings and answers "do not know" on a
// desktop that does not have them. The *_known() forms carry that
// distinction; the plain bools answer false for unknown, so callers must
// only seed when the app has no stored value yet.

#include "os_queries.h"

namespace afterhours {
namespace os {

inline std::optional<bool> reduced_motion_known() {
#if defined(__APPLE__)
  return detail::mac_workspace_bool("accessibilityDisplayShouldReduceMotion");
#elif defined(_WIN32)
  // SPI_GETCLIENTAREAANIMATION: the "animation effects" switch.
  const auto animation = detail::win_spi_bool(0x1042);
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
  // SPI_GETHIGHCONTRAST, HCF_HIGHCONTRASTON
  return SystemParametersInfoW(0x0042, sizeof(hc), &hc, 0)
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

// The settings change in System Settings while the app is in the
// background, which is exactly when the user went to change them. Call
// with the window's focus each frame; returns true once, on the gain that
// brought different answers, so the app re-seeds what it did not store.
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

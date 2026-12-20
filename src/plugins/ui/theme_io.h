#pragma once

// Reading and writing Theme as a flat text file, so tweaking a color is an
// edit-and-save instead of a recompile.
//
//   # comments run to end of line
//   background = #0C1B33
//   primary    = #47A8BD
//   roundness  = 0.5
//   click_activation_mode = Press
//
// Colors are driven off Theme::Usage rather than a hand-written list, so a
// usage added to the enum is serialized without touching this file. The
// scalars use member-pointer tables for the same reason: the field list is
// written once and both save and load read it.
//
// Not covered: language_fonts and font_sizing. Fonts are asset wiring, not the
// color-iteration loop this exists for, and FontSizing overloads its sign to
// mean "user-set vs interpolated", which does not survive a naive round trip.

#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "../../config.h"
#include "../../core/system.h"
#include "theme.h"

namespace afterhours {
namespace ui {
namespace theme_io {

// ---------------------------------------------------------------------------
// Field tables. Add a member here and it is read, written, and round-tripped.
// ---------------------------------------------------------------------------
// Bounds mirror the Theme::Builder clamps; fields the Builder leaves alone
// get the full float range (parse_float has already rejected non-finite).
struct FloatField {
  std::string_view name;
  float Theme::*member;
  float lo = std::numeric_limits<float>::lowest();
  float hi = std::numeric_limits<float>::max();
};
inline constexpr FloatField float_fields[] = {
    {"roundness", &Theme::roundness},
    {"panel_corner_radius", &Theme::panel_corner_radius},
    {"focus_ring_thickness", &Theme::focus_ring_thickness},
    {"focus_ring_offset", &Theme::focus_ring_offset},
    {"disabled_opacity", &Theme::disabled_opacity, 0.f, 1.f},
    {"ui_scale", &Theme::ui_scale, 0.5f, 3.f},
    {"text_scale", &Theme::text_scale, 0.5f, 3.f},
};

// ---------------------------------------------------------------------------
// Key matching. A hand-edited file should not care about case or underscores,
// so "font_muted", "FontMuted" and "fontmuted" all name Usage::FontMuted.
// ---------------------------------------------------------------------------
std::string normalize(std::string_view s);

// "FontMuted" -> "font_muted", so written files match the C++ field names.
std::string to_snake(std::string_view camel);

// Enum value whose name matches `text` ignoring case/underscores.
template <typename E> std::optional<E> enum_from(std::string_view text) {
  const std::string want = normalize(text);
  for (E value : magic_enum::enum_values<E>())
    if (normalize(magic_enum::enum_name(value)) == want)
      return value;
  return std::nullopt;
}

// ---------------------------------------------------------------------------
// Scalars
// ---------------------------------------------------------------------------

/// #RGB is not accepted; only #RRGGBB and #RRGGBBAA. Alpha defaults to opaque.
std::optional<Color> parse_color(std::string_view text);

std::string format_color(const Color &c);

/// Rejects trailing garbage ("1.0abc"), which strtof would silently accept,
/// and the non-finite spellings ("nan", "inf") strtof also accepts.
std::optional<float> parse_float(std::string_view text);

// ---------------------------------------------------------------------------
// Read
// ---------------------------------------------------------------------------

struct ApplyResult {
  int applied = 0;
  int errors = 0;
};

std::string_view trim(std::string_view s);

/// Applies every recognized `key = value` onto `theme`, leaving unmentioned
/// properties at whatever they already were -- so a file may be a partial
/// override of a base theme.
///
/// A bad line costs that one property, not the file: it is counted in
/// `errors`, logged with its line number, and parsing continues. This is a
/// hand-edited file, so a typo must not silently swap in a default theme.
ApplyResult read_into(std::string_view text, Theme &theme);

// ---------------------------------------------------------------------------
// Write
// ---------------------------------------------------------------------------

std::string to_string(const Theme &theme);

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

bool save(const Theme &theme, const std::filesystem::path &path);

/// Starts from `base` (a default Theme unless given), so a file listing only
/// `primary` changes only that. std::nullopt means the file could not be read;
/// a file that parsed with errors still returns the theme it managed to build,
/// since dropping every good line over one typo is worse than a warning.
std::optional<Theme> load(const std::filesystem::path &path,
                          Theme base = Theme{});

// ---------------------------------------------------------------------------
// Hot reload
// ---------------------------------------------------------------------------

/// Watches a theme file and reloads it into ThemeDefaults when it changes, so
/// a color tweak shows up on save instead of on rebuild. Register it like any
/// other system:
///
///     ui::setup<>(systems,
///                 std::make_unique<ui::theme_io::HotReloadTheme>("app.theme"),
///                 std::make_unique<MyUISystem>());
///
/// Writes ThemeDefaults, which BeginUIContextManager copies into every context
/// each frame, so a reload lands on the next frame with nothing else to wire.
///
/// Unlike load(), the file here is authoritative: it is read onto a default
/// Theme, so deleting a line restores that property's default rather than
/// leaving the last value stuck. The file this seeds is complete, so that only
/// comes up if you delete lines yourself.
struct HotReloadTheme : System<> {
  std::filesystem::path path;
  float poll_seconds;
  float elapsed;
  std::filesystem::file_time_type stamp{};
  bool tried_seed = false;

  explicit HotReloadTheme(std::filesystem::path file, float poll = 0.25f)
      : path(std::move(file)), poll_seconds(poll),
        // Start due, so an existing file is picked up on the first frame.
        elapsed(poll) {}

  bool should_iterate() const override { return false; }

  void once(float dt) override;
};

} // namespace theme_io
} // namespace ui
} // namespace afterhours

#ifndef AH_COMPILED
#include "theme_io_impl.h"
#endif

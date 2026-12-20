#pragma once

// Theme reading, writing and hot reload. Included by theme_io.h in
// header-only mode, and by src/lib/theme_io.cpp in compiled mode. The
// file work goes through the file_io seam, never the files plugin, so
// a UI game links no platform folders and no journal for a theme, and
// a theme served by a registered virtual-file callback still is.
// <sstream> is here because only the writer names it.

#include "theme_io.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "../file_io.h"

namespace afterhours {
namespace ui {
namespace theme_io {

// ---------------------------------------------------------------------------
// Key matching. A hand-edited file should not care about case or underscores,
// so "font_muted", "FontMuted" and "fontmuted" all name Usage::FontMuted.
// ---------------------------------------------------------------------------
AH_DEF std::string normalize(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    if (c == '_' || c == '-' || c == ' ')
      continue;
    out.push_back(static_cast<char>(
        (c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c));
  }
  return out;
}

// "FontMuted" -> "font_muted", so written files match the C++ field names.
AH_DEF std::string to_snake(std::string_view camel) {
  std::string out;
  for (size_t i = 0; i < camel.size(); i++) {
    char c = camel[i];
    if (c >= 'A' && c <= 'Z') {
      if (i > 0)
        out.push_back('_');
      out.push_back(static_cast<char>(c - 'A' + 'a'));
    } else {
      out.push_back(c);
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// Scalars
// ---------------------------------------------------------------------------

/// #RGB is not accepted; only #RRGGBB and #RRGGBBAA. Alpha defaults to opaque.
AH_DEF std::optional<Color> parse_color(std::string_view text) {
  if (!text.empty() && text.front() == '#')
    text.remove_prefix(1);
  if (text.size() != 6 && text.size() != 8)
    return std::nullopt;

  unsigned int channels[4] = {0, 0, 0, 255};
  for (size_t i = 0; i < text.size(); i += 2) {
    unsigned int value = 0;
    for (size_t j = 0; j < 2; j++) {
      const char c = text[i + j];
      unsigned int digit;
      if (c >= '0' && c <= '9')
        digit = static_cast<unsigned int>(c - '0');
      else if (c >= 'a' && c <= 'f')
        digit = static_cast<unsigned int>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F')
        digit = static_cast<unsigned int>(c - 'A' + 10);
      else
        return std::nullopt;
      value = value * 16 + digit;
    }
    channels[i / 2] = value;
  }
  return Color{static_cast<unsigned char>(channels[0]),
               static_cast<unsigned char>(channels[1]),
               static_cast<unsigned char>(channels[2]),
               static_cast<unsigned char>(channels[3])};
}

AH_DEF std::string format_color(const Color &c) {
  char buf[10];
  snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", c.r, c.g, c.b, c.a);
  return std::string(buf);
}

/// Rejects trailing garbage ("1.0abc"), which strtof would silently accept,
/// and the non-finite spellings ("nan", "inf") strtof also accepts.
AH_DEF std::optional<float> parse_float(std::string_view text) {
  const std::string owned(text);
  try {
    size_t consumed = 0;
    const float value = std::stof(owned, &consumed);
    if (consumed != owned.size() || !std::isfinite(value))
      return std::nullopt;
    return value;
  } catch (...) {
    return std::nullopt;
  }
}

AH_DEF std::string_view trim(std::string_view s) {
  const auto is_space = [](char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
  };
  while (!s.empty() && is_space(s.front()))
    s.remove_prefix(1);
  while (!s.empty() && is_space(s.back()))
    s.remove_suffix(1);
  return s;
}

AH_DEF ApplyResult read_into(std::string_view text, Theme &theme) {
  ApplyResult result;
  int line_number = 0;

  while (!text.empty()) {
    const size_t newline = text.find('\n');
    std::string_view line = text.substr(0, newline);
    text = (newline == std::string_view::npos) ? std::string_view{}
                                               : text.substr(newline + 1);
    line_number++;

    // Comments have to be stripped per-side of the '=', because a color value
    // legitimately starts with '#'. On the key side any '#' is a comment; on
    // the value side only a '#' after the first character is.
    const size_t equals = line.find('=');
    if (equals == std::string_view::npos) {
      if (const size_t comment = line.find('#');
          comment != std::string_view::npos)
        line = line.substr(0, comment);
      line = trim(line);
      if (line.empty())
        continue;
      log_warn("theme line {}: expected 'key = value', got '{}'", line_number,
               std::string(line));
      result.errors++;
      continue;
    }

    const std::string_view key = trim(line.substr(0, equals));
    if (key.find('#') != std::string_view::npos)
      continue; // the whole line is commented out, e.g. "# primary = #FFF"

    std::string_view value = trim(line.substr(equals + 1));
    const size_t value_comment =
        value.find('#', (!value.empty() && value.front() == '#') ? 1 : 0);
    if (value_comment != std::string_view::npos)
      value = trim(value.substr(0, value_comment));

    if (key.empty() || value.empty()) {
      log_warn("theme line {}: expected 'key = value', got '{}'", line_number,
               std::string(trim(line)));
      result.errors++;
      continue;
    }
    const std::string key_norm = normalize(key);

    const auto fail = [&](const char *what) {
      log_warn("theme line {}: {} '{}' for '{}'", line_number, what,
               std::string(value), std::string(key));
      result.errors++;
    };

    // Colors, keyed by Theme::Usage name.
    if (auto usage = enum_from<Theme::Usage>(key);
        usage && Theme::is_valid(*usage)) {
      if (auto color = parse_color(value)) {
        theme.set_color(*usage, *color);
        result.applied++;
      } else {
        fail("bad color");
      }
      continue;
    }

    bool matched = false;
    for (const auto &[name, member, lo, hi] : float_fields) {
      if (key_norm != normalize(name))
        continue;
      matched = true;
      if (auto number = parse_float(value)) {
        const float clamped = std::clamp(*number, lo, hi);
        if (clamped != *number)
          log_warn("theme line {}: '{}' = {} clamped to {}", line_number,
                   std::string(key), *number, clamped);
        theme.*member = clamped;
        result.applied++;
      } else {
        fail("bad number");
      }
      break;
    }
    if (matched)
      continue;

    if (key_norm == normalize("click_activation_mode")) {
      if (auto mode = enum_from<ClickActivationMode>(value)) {
        theme.click_activation_mode = *mode;
        result.applied++;
      } else {
        fail("unknown mode");
      }
      continue;
    }
    if (key_norm == normalize("highlight_mode")) {
      if (auto mode = enum_from<HighlightMode>(value)) {
        theme.highlight_mode = *mode;
        result.applied++;
      } else {
        fail("unknown mode");
      }
      continue;
    }

    log_warn("theme line {}: unknown key '{}'", line_number, std::string(key));
    result.errors++;
  }

  return result;
}

// ---------------------------------------------------------------------------
// Write
// ---------------------------------------------------------------------------

AH_DEF std::string to_string(const Theme &theme) {
  std::ostringstream out;
  out << "# afterhours theme\n\n";

  for (Theme::Usage usage : magic_enum::enum_values<Theme::Usage>()) {
    if (!Theme::is_valid(usage))
      continue; // Custom/Default/None are markers, not colors.
    out << to_snake(magic_enum::enum_name(usage)) << " = "
        << format_color(theme.color_ref(usage)) << "\n";
  }

  out << "\n";
  for (const auto &[name, member, lo, hi] : float_fields) {
    (void)lo;
    (void)hi;
    out << name << " = " << (theme.*member) << "\n";
  }

  out << "\nclick_activation_mode = "
      << magic_enum::enum_name(theme.click_activation_mode) << "\n";
  out << "highlight_mode = " << magic_enum::enum_name(theme.highlight_mode)
      << "\n";

  return out.str();
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

AH_DEF bool save(const Theme &theme, const std::filesystem::path &path) {
  if (!file_io::write_string_atomic(path, to_string(theme))) {
    log_error("could not write theme file: {}", path.string());
    return false;
  }
  return true;
}

AH_DEF std::optional<Theme> load(const std::filesystem::path &path,
                               Theme base) {
  const auto text = file_io::read_string(path);
  if (!text) {
    log_warn("could not open theme file: {}", path.string());
    return std::nullopt;
  }
  read_into(*text, base);
  return base;
}

AH_DEF void HotReloadTheme::once(float dt) {
  elapsed += dt;
  if (elapsed < poll_seconds)
    return;
  elapsed = 0.f;

  std::error_code ec;
  const auto modified = std::filesystem::last_write_time(path, ec);
  if (ec) {
    // No file yet: write the live theme out once so there is something to
    // edit, rather than making the user learn the format from the source.
    if (!tried_seed) {
      tried_seed = true;
      if (save(imm::ThemeDefaults::get().theme, path))
        log_info("wrote starting theme to {}", path.string());
    }
    return;
  }
  if (modified == stamp)
    return;
  stamp = modified;

  const auto text = file_io::read_string(path);
  if (!text)
    return;

  Theme fresh;
  const ApplyResult result = read_into(*text, fresh);
  // ponytail: catches the common case of reading while an editor is
  // mid-write (file momentarily empty). A partially-flushed file that still
  // has some valid lines will apply and then correct itself on the next
  // save; atomic read-retry if that turns out to be annoying in practice.
  if (result.applied == 0) {
    log_warn("theme file {} had nothing usable; keeping current theme",
             path.string());
    return;
  }
  imm::ThemeDefaults::get().theme = fresh;
}

} // namespace theme_io
} // namespace ui
} // namespace afterhours

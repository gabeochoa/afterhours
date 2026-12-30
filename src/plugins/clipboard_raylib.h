#pragma once

// Clipboard for clipboard.h on native raylib.

namespace afterhours::clipboard::detail {

inline void set_text(std::string_view text) {
  set_c_text(raylib::SetClipboardText, text);
}

inline std::string get_text() { return get_c_text(raylib::GetClipboardText); }

inline bool has_text() { return has_c_text(raylib::GetClipboardText); }

} // namespace afterhours::clipboard::detail

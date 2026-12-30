#pragma once

// Clipboard for clipboard.h on sokol, every platform it runs on.
// Requires desc.enable_clipboard = true in sapp_desc setup.

namespace afterhours::clipboard::detail {

inline void set_text(std::string_view text) {
  set_c_text(sapp_set_clipboard_string, text);
}

inline std::string get_text() {
  return get_c_text(sapp_get_clipboard_string);
}

inline bool has_text() { return has_c_text(sapp_get_clipboard_string); }

} // namespace afterhours::clipboard::detail

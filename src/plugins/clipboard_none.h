#pragma once

// Clipboard for clipboard.h with no backend clipboard (none/psx).

namespace afterhours::clipboard::detail {

inline void set_text(std::string_view) {
  warn_once(0, "@notimplemented clipboard::set_text on this backend "
               "(no raylib/sokol); text is dropped");
}

inline std::string get_text() {
  warn_once(0, "@notimplemented clipboard::get_text on this backend "
               "(no raylib/sokol); returning empty");
  return "";
}

inline bool has_text() {
  warn_once(0, "@notimplemented clipboard::has_text on this backend "
               "(no raylib/sokol); returning false");
  return false;
}

} // namespace afterhours::clipboard::detail

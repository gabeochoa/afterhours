
#pragma once

#include <cstdlib>
#include <functional>
#include <cstring>
#include <string>

#include "../../developer.h"
#include "../../graphics_common.h"
#include "../../warn_once.h"
#include "budget.h"

namespace afterhours {

using Font = FontType;

inline Font charge_font_atlas(const char *what) {
  return Font{psx::budget::alloc_texture(256, 256, what).id};
}

inline Font load_font_from_file(const char *path, int = 0) {
  return charge_font_atlas(path ? path : "font atlas");
}
inline Font load_font_from_file_with_codepoints(const char *path, int *, int,
                                                int = 32) {
  log_warn("Codepoint-based font loading not supported without a backend");
  return charge_font_atlas(path ? path : "font atlas");
}
inline Font load_font_from_memory(const unsigned char *, int, const char *,
                                  int = 0) {
  return charge_font_atlas("font atlas (memory)");
}

inline void unload_font(Font &font) {
  psx::budget::free_texture(font.budget_id);
  font = Font();
}

inline Font load_font_for_string(const std::string &, const std::string &,
                                 int = 96) {
  return charge_font_atlas("font atlas (string)");
}

inline bool font_same_face(const Font a, const Font b) {
  return a.budget_id == b.budget_id;
}

} // namespace afterhours

#include "../none/font_measure.h"

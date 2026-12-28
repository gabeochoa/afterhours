#pragma once

#include <string>

namespace afterhours {

// One codepoint as UTF-8, empty when it isn't one. Lives here rather than
// in font_atlas.h or the ui text code so neither side needs the other's
// headers to encode a character.
inline std::string codepoint_to_utf8(int cp) {
  std::string r;
  if (cp < 0 || cp >= 0x110000)
    return r;
  if (cp < 0x80) {
    r += static_cast<char>(cp);
  } else if (cp < 0x800) {
    r += static_cast<char>(0xC0 | ((cp >> 6) & 0x1F));
    r += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    r += static_cast<char>(0xE0 | ((cp >> 12) & 0x0F));
    r += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    r += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    r += static_cast<char>(0xF0 | ((cp >> 18) & 0x07));
    r += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    r += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    r += static_cast<char>(0x80 | (cp & 0x3F));
  }
  return r;
}

} // namespace afterhours

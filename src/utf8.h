#pragma once

// UTF-8, once. Light on purpose: the lite file system, text units, text
// input, and the font catalog all need this and must not include each other.

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace afterhours::utf8 {

inline uint32_t decode(std::string_view s, size_t &i) {
  const unsigned char c = static_cast<unsigned char>(s[i]);
  uint32_t cp = c;
  size_t len = 1;
  if (c >= 0xF0) { cp = c & 0x07; len = 4; }
  else if (c >= 0xE0) { cp = c & 0x0F; len = 3; }
  else if (c >= 0xC0) { cp = c & 0x1F; len = 2; }
  for (size_t k = 1; k < len && i + k < s.size(); ++k)
    cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
  i = std::min(i + len, s.size()); // truncated tail must not overrun
  return cp;
}

// Unit length at s[i]; sets valid (RFC 3629; invalid takes max subpart).
inline size_t utf8_unit_length(std::string_view s, size_t i, bool &valid) {
  const unsigned char c = static_cast<unsigned char>(s[i]);
  if (c < 0x80) {
    valid = true;
    return 1;
  }
  size_t len = 0;
  unsigned char lo = 0x80, hi = 0xBF;
  if (c >= 0xC2 && c <= 0xDF)
    len = 2;
  else if (c == 0xE0) {
    len = 3;
    lo = 0xA0;
  } else if ((c >= 0xE1 && c <= 0xEC) || (c >= 0xEE && c <= 0xEF)) {
    len = 3;
  } else if (c == 0xED) {
    len = 3;
    hi = 0x9F;
  } else if (c == 0xF0) {
    len = 4;
    lo = 0x90;
  } else if (c >= 0xF1 && c <= 0xF3) {
    len = 4;
  } else if (c == 0xF4) {
    len = 4;
    hi = 0x8F;
  } else {
    valid = false;
    return 1;
  }
  const size_t avail = std::min(len, s.size() - i);
  if (avail >= 2) {
    const unsigned char b = static_cast<unsigned char>(s[i + 1]);
    if (b < lo || b > hi) {
      valid = false;
      return 1;
    }
  }
  for (size_t k = 2; k < avail; ++k) {
    if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) {
      valid = false;
      return k;
    }
  }
  if (avail < len) {
    valid = false;
    return avail;
  }
  valid = true;
  return len;
}

// Strict: bad units are U+FFFD and advance the maximal subpart.
inline std::uint32_t take(std::string_view s, std::size_t &i) {
  bool valid = false;
  const std::size_t n = utf8_unit_length(s, i, valid);
  if (!valid) {
    i += n;
    return 0xFFFD;
  }
  return decode(s, i);
}

inline void append(std::string &out, std::uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

} // namespace afterhours::utf8

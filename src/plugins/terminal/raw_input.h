#pragma once

#include "../key_codes.h"
#include "console.h"

#include <cstddef>
#include <functional>
#include <string>

namespace afterhours::terminal {

// For hand-drawn games: the panel owns this input when the imm UI is present.
struct RawInput {
  bool open = false;
  int toggle_key = keys::GRAVE;
  size_t max_input = 256;
};

struct RawInputKeys {
  std::function<bool(int)> is_pressed;
  std::function<int()> get_char;
};

namespace raw_input_detail {
inline void drain_chars(const RawInputKeys &keys) {
  if (!keys.get_char) return;
  while (keys.get_char() > 0) {
  }
}
inline std::string encode_utf8(int cp) {
  std::string out;
  if (cp < 0x80) out += static_cast<char>(cp);
  else if (cp < 0x800) {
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
  return out;
}
} // namespace raw_input_detail

inline bool update_raw_input(RawInput &state, Console &console,
                             const RawInputKeys &keys) {
  if (!keys.is_pressed) return state.open;
  if (keys.is_pressed(state.toggle_key)) {
    state.open = !state.open;
    raw_input_detail::drain_chars(keys);
    return true;
  }
  if (!state.open) return false;
  if (keys.is_pressed(keys::ESCAPE)) {
    state.open = false;
    raw_input_detail::drain_chars(keys);
    return true;
  }
  if (keys.is_pressed(keys::ENTER) || keys.is_pressed(keys::KP_ENTER))
    console.submit();
  else if (keys.is_pressed(keys::TAB))
    console.complete_input();
  else if (keys.is_pressed(keys::BACKSPACE)) {
    while (!console.input.empty() &&
           (static_cast<unsigned char>(console.input.back()) & 0xC0) == 0x80)
      console.input.pop_back();
    if (!console.input.empty()) console.input.pop_back();
  } else if (keys.is_pressed(keys::UP))
    console.previous();
  else if (keys.is_pressed(keys::DOWN))
    console.next();
  else {
    if (!keys.get_char) return true;
    for (int cp = keys.get_char(); cp > 0; cp = keys.get_char()) {
      if (cp < 32 || cp == 127 || cp > 0x10FFFF ||
          (cp >= 0xD800 && cp <= 0xDFFF))
        continue;
      const std::string encoded = raw_input_detail::encode_utf8(cp);
      if (console.input.size() + encoded.size() <= state.max_input)
        console.input += encoded;
    }
    return true;
  }
  raw_input_detail::drain_chars(keys);
  return true;
}

} // namespace afterhours::terminal

#pragma once

#include "../../input_system.h"
#include "../../../core/key_codes.h"

#include <string_view>
#include <utility>
#include <vector>

namespace afterhours {
namespace text_input {

inline const auto &default_text_chord_table() {
  using KeyChord = input::KeyChord;
  constexpr uint8_t SHIFT = KeyChord::MOD_SHIFT;
#if defined(__APPLE__)
  constexpr uint8_t PRIMARY = KeyChord::MOD_SUPER;
  constexpr uint8_t WORD = KeyChord::MOD_ALT;
#else
  constexpr uint8_t PRIMARY = KeyChord::MOD_CTRL;
  constexpr uint8_t WORD = KeyChord::MOD_CTRL;
#endif
  static const std::pair<std::string_view, std::vector<KeyChord>> table[] = {
      {"TextBackspace", {KeyChord{keys::BACKSPACE, 0}}},
      {"TextDelete", {KeyChord{keys::DELETE_KEY, 0}}},
      {"TextCopy", {KeyChord{keys::C, PRIMARY}}},
      {"TextCut", {KeyChord{keys::X, PRIMARY}}},
      {"TextPaste", {KeyChord{keys::V, PRIMARY}}},
      {"TextUndo", {KeyChord{keys::Z, PRIMARY}}},
      {"TextSelectAll", {KeyChord{keys::A, PRIMARY}}},
      {"TextRedo", {KeyChord{keys::Z, static_cast<uint8_t>(PRIMARY | SHIFT)}
#if !defined(__APPLE__)
                    ,
                    KeyChord{keys::Y, PRIMARY}
#endif
                    }},
      {"TextDeleteWordBack", {KeyChord{keys::BACKSPACE, WORD}}},
      {"TextDeleteWordForward", {KeyChord{keys::DELETE_KEY, WORD}}},
      {"TextWordLeft", {KeyChord{keys::LEFT, WORD}}},
      {"TextWordRight", {KeyChord{keys::RIGHT, WORD}}},
      {"TextSelectLeft", {KeyChord{keys::LEFT, SHIFT}}},
      {"TextSelectRight", {KeyChord{keys::RIGHT, SHIFT}}},
#if defined(__APPLE__)
      {"TextHome", {KeyChord{keys::HOME, 0}, KeyChord{keys::LEFT, PRIMARY},
                    KeyChord{keys::A, KeyChord::MOD_CTRL}}},
      {"TextEnd", {KeyChord{keys::END, 0}, KeyChord{keys::RIGHT, PRIMARY},
                   KeyChord{keys::E, KeyChord::MOD_CTRL}}},
      {"TextDeleteLineBack", {KeyChord{keys::BACKSPACE, PRIMARY}}},
      {"TextDeleteLineForward", {KeyChord{keys::K, KeyChord::MOD_CTRL}}},
#else
      {"TextHome", {KeyChord{keys::HOME, 0}}},
      {"TextEnd", {KeyChord{keys::END, 0}}},
      {"TextDeleteLineBack",
       {KeyChord{keys::BACKSPACE,
                 static_cast<uint8_t>(KeyChord::MOD_CTRL | SHIFT)}}},
#endif
  };
  return table;
}

inline bool has_default_text_chord(std::string_view name) {
  for (const auto &[entry_name, chords] : default_text_chord_table())
    if (entry_name == name)
      return !chords.empty();
  return false;
}

inline bool default_text_chord_pressed(std::string_view name, bool repeat) {
  const uint8_t mods = input::get_current_modifiers();
  for (const auto &[entry_name, chords] : default_text_chord_table()) {
    if (entry_name != name) continue;
    for (const auto &chord : chords)
      if (chord.required_modifiers == mods &&
          (repeat ? input::is_key_pressed_repeat(chord.key)
                  : input::is_key_pressed(chord.key)))
        return true;
  }
  return false;
}

// Bare keys and host-named actions claim nothing.
template <typename InputAction>
inline std::vector<input::KeyChord> default_text_chord_claims() {
  std::vector<input::KeyChord> claims;
  for (const auto &[name, chords] : default_text_chord_table()) {
    if (magic_enum::enum_contains<InputAction>(name))
      continue;
    for (const auto &chord : chords)
      if (chord.required_modifiers != 0)
        claims.push_back(chord);
  }
  return claims;
}

template <typename InputAction>
inline void register_default_text_chord_claims() {
  input::set_default_chord_claims(default_text_chord_claims<InputAction>());
}

} // namespace text_input
} // namespace afterhours

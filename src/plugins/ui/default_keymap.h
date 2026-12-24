#pragma once

// Modifiers are explicit (0 included): the mapping reading makes 0 permissive
// so Backspace doesn't claim itself and drop WidgetBack, while the widget
// fallback matches exactly and lets Shift extend movement rows. No kill ring
// or Ctrl+O/L; Home/End stay line motion, and emacs rows are empty off macOS.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../../vendor/magic_enum/magic_enum.hpp"
#endif

#include "../input_system.h"

namespace afterhours {
namespace ui {

struct DefaultTextBinding {
    std::string_view name;
    std::vector<input::KeyChord> chords;
    bool shift_extends = false;
};

inline const std::vector<DefaultTextBinding> &default_text_bindings() {
    using KeyChord = input::KeyChord;
    constexpr uint8_t SHIFT = KeyChord::MOD_SHIFT;
    constexpr uint8_t CTRL = KeyChord::MOD_CTRL;
#if defined(__APPLE__)
    constexpr uint8_t PRIMARY = KeyChord::MOD_SUPER;
    constexpr uint8_t WORD = KeyChord::MOD_ALT;
#else
    constexpr uint8_t PRIMARY = KeyChord::MOD_CTRL;
    constexpr uint8_t WORD = KeyChord::MOD_CTRL;
#endif
    static const std::vector<DefaultTextBinding> table = {
#if defined(__APPLE__)
        {"TextBackspace",
         {KeyChord{keys::BACKSPACE, 0}, KeyChord{keys::H, CTRL}}},
        {"TextDelete", {KeyChord{keys::DELETE_KEY, 0}, KeyChord{keys::D, CTRL}}},
#else
        {"TextBackspace", {KeyChord{keys::BACKSPACE, 0}}},
        {"TextDelete", {KeyChord{keys::DELETE_KEY, 0}}},
#endif
        {"TextCopy", {KeyChord{keys::C, PRIMARY}}},
        {"TextCut", {KeyChord{keys::X, PRIMARY}}},
        {"TextPaste", {KeyChord{keys::V, PRIMARY}}},
        {"TextUndo", {KeyChord{keys::Z, PRIMARY}}},
        {"TextSelectAll", {KeyChord{keys::A, PRIMARY}}},
        {"TextRedo",
         {KeyChord{keys::Z, static_cast<uint8_t>(PRIMARY | SHIFT)}
#if !defined(__APPLE__)
          ,
          KeyChord{keys::Y, PRIMARY}
#endif
         }},
#if defined(__APPLE__)
        {"TextDeleteWordBack",
         {KeyChord{keys::BACKSPACE, WORD}, KeyChord{keys::W, CTRL}}},
#else
        {"TextDeleteWordBack", {KeyChord{keys::BACKSPACE, WORD}}},
#endif
        {"TextDeleteWordForward", {KeyChord{keys::DELETE_KEY, WORD}}},
        {"TextWordLeft", {KeyChord{keys::LEFT, WORD}}, true},
        {"TextWordRight", {KeyChord{keys::RIGHT, WORD}}, true},
        {"TextSelectLeft", {KeyChord{keys::LEFT, SHIFT}}},
        {"TextSelectRight", {KeyChord{keys::RIGHT, SHIFT}}},
#if defined(__APPLE__)
        {"TextHome",
         {KeyChord{keys::HOME, 0}, KeyChord{keys::LEFT, PRIMARY},
          KeyChord{keys::A, CTRL}},
         true},
        {"TextEnd",
         {KeyChord{keys::END, 0}, KeyChord{keys::RIGHT, PRIMARY},
          KeyChord{keys::E, CTRL}},
         true},
        {"TextDeleteLineBack",
         {KeyChord{keys::BACKSPACE, PRIMARY}, KeyChord{keys::U, CTRL}}},
        {"TextDeleteLineForward",
         {KeyChord{keys::DELETE_KEY, PRIMARY}, KeyChord{keys::K, CTRL}}},
        {"TextCharLeft", {KeyChord{keys::B, CTRL}}, true},
        {"TextCharRight", {KeyChord{keys::F, CTRL}}, true},
        {"TextLineUp", {KeyChord{keys::P, CTRL}}, true},
        {"TextLineDown", {KeyChord{keys::N, CTRL}}, true},
        {"TextDocumentStart", {KeyChord{keys::UP, PRIMARY}}, true},
        {"TextDocumentEnd", {KeyChord{keys::DOWN, PRIMARY}}, true},
        {"TextPageUp", {KeyChord{keys::PAGE_UP, 0}}, true},
        {"TextPageDown",
         {KeyChord{keys::PAGE_DOWN, 0}, KeyChord{keys::V, CTRL}},
         true},
        {"TextTranspose", {KeyChord{keys::T, CTRL}}},
#else
        {"TextHome", {KeyChord{keys::HOME, 0}}, true},
        {"TextEnd", {KeyChord{keys::END, 0}}, true},
        {"TextDeleteLineBack",
         {KeyChord{keys::BACKSPACE, static_cast<uint8_t>(CTRL | SHIFT)}}},
        {"TextDeleteLineForward", {}},
        {"TextCharLeft", {}},
        {"TextCharRight", {}},
        {"TextLineUp", {}},
        {"TextLineDown", {}},
        {"TextDocumentStart", {KeyChord{keys::HOME, CTRL}}, true},
        {"TextDocumentEnd", {KeyChord{keys::END, CTRL}}, true},
        {"TextPageUp", {KeyChord{keys::PAGE_UP, 0}}, true},
        {"TextPageDown", {KeyChord{keys::PAGE_DOWN, 0}}, true},
        {"TextTranspose", {}},
#endif
    };
    return table;
}

template <typename InputAction>
inline bool leave_unbound(input::ProvidesInputMapping::GameMapping &mapping,
                          std::string_view name) {
    const auto value = magic_enum::enum_cast<InputAction>(name);
    if (!value) return false;
    mapping[static_cast<int>(*value)] = {};
    return true;
}

struct KeymapReport {
    std::vector<std::string> bound;               // named, with keys
    std::vector<std::string> defaulted;           // not named; library chord
    std::vector<std::string> deliberately_unbound; // named, empty row
    std::vector<std::string> forgotten;           // named, no row at all
    std::vector<std::string> platform_unbound;    // no chord on this platform
};

template <typename InputAction>
inline KeymapReport keymap_report(
    const input::ProvidesInputMapping::GameMapping &mapping) {
    KeymapReport report;
    for (const auto &binding : default_text_bindings()) {
        const std::string name(binding.name);
        const auto value = magic_enum::enum_cast<InputAction>(binding.name);
        if (!value) {
            (binding.chords.empty() ? report.platform_unbound
                                    : report.defaulted)
                .push_back(name);
            continue;
        }
        const auto it = mapping.find(static_cast<int>(*value));
        if (it == mapping.end())
            (binding.chords.empty() ? report.platform_unbound
                                    : report.forgotten)
                .push_back(name);
        else if (it->second.empty())
            report.deliberately_unbound.push_back(name);
        else
            report.bound.push_back(name);
    }
    return report;
}

} // namespace ui
} // namespace afterhours

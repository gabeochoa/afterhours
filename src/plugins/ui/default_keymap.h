#pragma once

// The one platform text keymap, and the two ways it is read.
//
// default_keymap() (utilities.h) binds these into a host's action mapping,
// where chords match as a subset and a bare key is permissive. The widgets'
// fallback for a name the host enum lacks (text_input/utils.h) reads the
// same rows exactly, because no suppression pass stands between a raw key
// and the field. Those readings used to be two tables in two shapes, and
// they could drift without a test noticing; a row here is now both.
//
// Modifiers are written for every chord, 0 included. The keymap reading
// turns a 0 back into a permissive bare key -- an explicit 0 would claim
// Backspace in suppression and drop WidgetBack beside it -- and the exact
// reading takes 0 at its word. shift_extends marks movement: the exact
// reading also accepts Shift on top, which is where Cmd+Shift+Up extending
// a selection comes from for a host that never named the action. The keymap
// reading never needed the flag, since subset matching already let Shift in.
//
// macOS is the Cocoa set. Option is the word modifier, Command the line and
// document modifier, and Control carries the emacs chords instead of being
// a second Command: A/E line ends, B/F characters, P/N lines, H/D deletes,
// W/U/K kills, T transpose, V page down, with Cmd+Delete beside Ctrl+K and
// Cmd+Up/Down as the document ends. Not here, deliberately: the kill ring
// (Ctrl+Y has nothing to yank until kills are remembered, and inventing a
// one-slot ring that disagrees with the clipboard is worse than none),
// Ctrl+O/Ctrl+L (open-line and centre are view operations no widget here
// owns), and Home/End as document motion (they stay line motion, as every
// consumer of TextHome already expects; Cmd+Up is the document).
// Elsewhere the emacs rows are empty rather than guessed at -- Ctrl+B is
// bold on Windows, not a character -- and a report says so by name.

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
        // No convention to bind, named so a report can say so.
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

// Say an action is deliberately unbound: the enum names it, no key fires it,
// and the library default stays out. That is the clipboard-verbs shape -- an
// app that owns paste itself names TextPaste so the default cannot run it a
// second time. An empty row is the record; a missing row is a forgotten one,
// and keymap_report() tells them apart.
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

// Which text names the library will default for, and which a host table has
// taken over, left unbound on purpose, or simply forgotten. Forgotten is
// the list worth printing at startup: naming an action without a row
// silently disables it, and until now nothing could say which ones.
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

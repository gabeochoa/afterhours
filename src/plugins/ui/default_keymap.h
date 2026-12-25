#pragma once


#include <cstdint>
#include <functional>
#include <string_view>
#include <utility>

#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../../vendor/magic_enum/magic_enum.hpp"
#endif

#include "../input_system.h"

namespace afterhours {
namespace ui {

/// Matched by name; missing names skipped.
template<typename InputAction>
static input::ProvidesInputMapping::GameMapping default_keymap() {
    using KeyChord = input::KeyChord;
    input::ProvidesInputMapping::GameMapping mapping;

    auto bind = [&mapping](std::string_view name, input::ValidInputs inputs) {
        if (auto value = magic_enum::enum_cast<InputAction>(name))
            mapping[static_cast<int>(*value)] = std::move(inputs);
    };

    // WidgetMod held: Shift+Tab reverses.
    bind("WidgetMod", {keys::LEFT_SHIFT, keys::RIGHT_SHIFT});
    bind("WidgetNext", {keys::TAB});
    bind("WidgetBack", {keys::BACKSPACE});
    bind("WidgetPress", {keys::ENTER, keys::SPACE});
    bind("WidgetUp", {keys::UP});
    bind("WidgetDown", {keys::DOWN});
    bind("WidgetLeft", {keys::LEFT});
    bind("WidgetRight", {keys::RIGHT});
    bind("MenuBack", {keys::ESCAPE});

    // Platform chords only; BACKSPACE double-bound.
    constexpr uint8_t SHIFT = KeyChord::MOD_SHIFT;
#if defined(__APPLE__)
    constexpr uint8_t PRIMARY = KeyChord::MOD_SUPER;
    constexpr uint8_t WORD = KeyChord::MOD_ALT;
#else
    constexpr uint8_t PRIMARY = KeyChord::MOD_CTRL;
    constexpr uint8_t WORD = KeyChord::MOD_CTRL;
#endif
    auto bind_primary = [&bind](std::string_view name, int key) {
        bind(name, {KeyChord{key, PRIMARY}});
    };
    auto bind_word = [&bind](std::string_view name, int key) {
        bind(name, {KeyChord{key, WORD}});
    };
    bind("TextBackspace", {keys::BACKSPACE});
    bind("TextDelete", {keys::DELETE_KEY});
    bind_primary("TextCopy", keys::C);
    bind_primary("TextCut", keys::X);
    bind_primary("TextPaste", keys::V);
    bind_primary("TextUndo", keys::Z);
    bind_primary("TextSelectAll", keys::A);
    bind_word("TextDeleteWordBack", keys::BACKSPACE);
    bind_word("TextDeleteWordForward", keys::DELETE_KEY);
    bind_word("TextWordLeft", keys::LEFT);
    bind_word("TextWordRight", keys::RIGHT);
    bind("TextSelectLeft", {KeyChord{keys::LEFT, SHIFT}});
    bind("TextSelectRight", {KeyChord{keys::RIGHT, SHIFT}});
#if defined(__APPLE__)
    bind("TextHome", {keys::HOME,
                      KeyChord{keys::LEFT, KeyChord::MOD_SUPER},
                      KeyChord{keys::A, KeyChord::MOD_CTRL}});
    bind("TextEnd", {keys::END,
                     KeyChord{keys::RIGHT, KeyChord::MOD_SUPER},
                     KeyChord{keys::E, KeyChord::MOD_CTRL}});
    bind("TextDeleteLineBack",
         {KeyChord{keys::BACKSPACE, KeyChord::MOD_SUPER}});
    bind("TextDeleteLineForward", {KeyChord{keys::K, KeyChord::MOD_CTRL}});
    bind("TextRedo", {KeyChord{keys::Z, static_cast<uint8_t>(PRIMARY | SHIFT)}});
#else
    bind("TextHome", {keys::HOME});
    bind("TextEnd", {keys::END});
    bind("TextDeleteLineBack",
         {KeyChord{keys::BACKSPACE,
                   static_cast<uint8_t>(KeyChord::MOD_CTRL | SHIFT)}});
    bind("TextRedo", {KeyChord{keys::Z, static_cast<uint8_t>(PRIMARY | SHIFT)},
                      KeyChord{keys::Y, PRIMARY}});
#endif

    return mapping;
}

template<typename InputAction>
static void warn_missing_text_actions() {}

}
}

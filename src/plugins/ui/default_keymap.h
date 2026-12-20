#pragma once

// The conventional bindings, without app setup. A hand-drawn text field
// reads the same chords the widgets do; it should not include the UI
// umbrella, the renderer, and the frame loop to learn that Cmd+C is copy.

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

/// Conventional key bindings for the UI's own actions.
///
/// Entries are matched to the caller's enum *by name*, so an app with extra
/// actions of its own gets the widget/text bindings for free and keeps the
/// rest; names the enum does not have are skipped. `afterhours::keys` values
/// are GLFW/raylib codes, so this is backend-independent.
///
///     auto m = ui::default_keymap<MyAction>();
///     m[(int)MyAction::Jump] = {keys::SPACE};   // add your own on top
template<typename InputAction>
static input::ProvidesInputMapping::GameMapping default_keymap() {
    using KeyChord = input::KeyChord;
    input::ProvidesInputMapping::GameMapping mapping;

    auto bind = [&mapping](std::string_view name, input::ValidInputs inputs) {
        if (auto value = magic_enum::enum_cast<InputAction>(name))
            mapping[static_cast<int>(*value)] = std::move(inputs);
    };

    // Focus movement. WidgetMod is held, not tapped: holding it turns
    // WidgetNext into WidgetBack, which is how Shift+Tab reverses.
    bind("WidgetMod", {keys::LEFT_SHIFT, keys::RIGHT_SHIFT});
    bind("WidgetNext", {keys::TAB});
    bind("WidgetBack", {keys::BACKSPACE});
    bind("WidgetPress", {keys::ENTER, keys::SPACE});
    bind("WidgetUp", {keys::UP});
    bind("WidgetDown", {keys::DOWN});
    bind("WidgetLeft", {keys::LEFT});
    bind("WidgetRight", {keys::RIGHT});
    bind("MenuBack", {keys::ESCAPE});

    // Text editing. BACKSPACE is deliberately double-bound with WidgetBack
    // above: the text systems only consume it while a field has focus.
    //
    // Chords follow the platform, not both at once: binding Cmd and Ctrl for
    // everything made macOS word ops fire on Cmd (where Cmd+Left is line
    // start, not word left) and gave Windows a Super key it does not have.
    // macOS follows NSText: clipboard/undo/select-all on Cmd, word ops on
    // Option, line motion on Cmd+arrows and Ctrl+A/E, delete-to-line-start
    // on Cmd+Backspace, delete-to-line-end on Ctrl+K. Elsewhere the same
    // surface is Ctrl-based, word ops included, with Ctrl+Shift+Backspace
    // for delete-to-line-start; delete-to-line-end has no convention there
    // and stays unbound (the action and EditCommand still work).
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

// Init asks; a build with no imm text input has nothing to warn about,
// and the field itself reports the names it misses when it is built.
template<typename InputAction>
static void warn_missing_text_actions() {}

} // namespace ui
} // namespace afterhours

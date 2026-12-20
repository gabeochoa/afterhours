#pragma once

// The input backend arms: raylib, sokol, and the stubs every other
// backend (none, PSX) answers with, plus the trackpad pinch that sits
// outside them. Included by input_system.h in header-only mode, and by
// src/lib/input_system.cpp in compiled mode. The API is declared once in
// the header; exactly one arm below is parsed, under the same conditions
// it was under when the arms lived in the class.
//
// The E2E branches are in the bodies, not the declarations, on purpose:
// a compiled game unit should not have to parse the injector to ask
// whether a key is down. The injector state itself is inline variables,
// so the game unit that injects and this unit that reads still share one
// copy. Drawing helpers, the window manager, the sokol backend and
// magic_enum are included here because only these bodies name them.

#include "input_system.h"

// Unconditional, as they were in the header, so a header-only unit that
// was handed drawing or the window manager through input_system.h still
// is. Only a compiled unit stops paying for them.
#include "../../vendor/magic_enum/magic_enum.hpp"
#include "../drawing_helpers.h"
#include "../warn_once.h"
#include "window_manager.h"

#ifdef AFTER_HOURS_SOKOL
#include "../backends/sokol/backend.h"
#endif

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#include "e2e_testing/test_input.h"
#endif

namespace afterhours {

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
static_assert(testing::input_injector::GAMEPAD_COUNT ==
              input::MAX_GAMEPAD_ID);
#endif

#ifdef AFTER_HOURS_USE_RAYLIB

AH_DEF input::MousePosition input::get_mouse_position() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        auto &m = testing::input_injector::detail::mouse;
        return {m.pos.x, m.pos.y};
    }
#endif
    const raylib::Vector2 raw = raylib::GetMousePosition();
    // Shared with content_to_window and with the sokol backend, so a
    // presented render texture and a hit test cannot drift apart. This
    // arithmetic used to live here and nowhere else, and consumers kept a
    // copy in step by comment.
    // GetScreenWidth/Height return device (framebuffer) pixels on scaled
    // Windows (GetRenderWidth magnitude) while GetMousePosition reports
    // logical units, so mapping with the framebuffer size over-divides
    // and floats the hit point toward the top-left. Use the logical
    // render size divided by the DPI scale, matching the content
    // resolution; a no-op at 1x, where the two agree.
    const auto dpi = raylib::GetWindowScaleDPI();
    const int win_w = static_cast<int>(static_cast<float>(
                           raylib::GetRenderWidth()) /
                       std::max(1.0f, dpi.x));
    const int win_h = static_cast<int>(static_cast<float>(
                           raylib::GetRenderHeight()) /
                       std::max(1.0f, dpi.y));
    const Vector2Type mapped = window_manager::window_to_content(
        Vector2Type{raw.x, raw.y}, win_w, win_h);
    return {mapped.x, mapped.y};
}

AH_DEF input::MousePosition input::get_mouse_delta() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        auto d = testing::input_injector::get_mouse_delta();
        return {d.x, d.y};
    }
#endif
    raylib::Vector2 v = raylib::GetMouseDelta();
    return {v.x, v.y};
}

AH_DEF bool input::is_mouse_button_up(const MouseButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_mouse_button_up(
        button, [](int b) { return raylib::IsMouseButtonUp(b); });
#else
    return raylib::IsMouseButtonUp(button);
#endif
}

AH_DEF bool input::is_mouse_button_down(const MouseButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        if (button == 0)
            return testing::input_injector::is_mouse_button_down();
        if (button == 1)
            return testing::input_injector::is_mouse_right_button_down();
        if (button == 2)
            return testing::input_injector::is_mouse_middle_button_down();
        return false;
    }
#endif
    return raylib::IsMouseButtonDown(button);
}

AH_DEF bool input::is_mouse_button_pressed(const MouseButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    // In test mode the injector already answers every reader in the
    // frame; outside it the backend is raylib::IsMouseButtonPressed,
    // which is broken on macOS (glfwSwapBuffers pumps Cocoa events
    // before PollInputEvents copies current to previous), so the
    // frame-sampled edges stand in for it.
    return testing::test_input::is_mouse_button_pressed(
        button, [](int b) { return mouse_button_pressed_from_edges(b); });
#else
    return mouse_button_pressed_from_edges(button);
#endif
}

AH_DEF bool input::is_mouse_button_released(const MouseButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_mouse_button_released(
        button, [](int b) { return raylib::IsMouseButtonReleased(b); });
#else
    return raylib::IsMouseButtonReleased(button);
#endif
}

AH_DEF bool input::is_gamepad_available(const GamepadID id) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_gamepad_available(
        id, raylib::IsGamepadAvailable);
#else
    return raylib::IsGamepadAvailable(id);
#endif
}
// False when there's no window and in E2E test mode, where the script
// is the only source of input and a real window losing focus mustn't
// blank it. The layered system only acts on having seen focus and then
// losing it, so a run that never reports focus polls normally.
AH_DEF bool input::is_window_focused() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) return false;
#endif
    return raylib::IsWindowFocused();
}

AH_DEF bool input::is_key_pressed(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_key_pressed(keycode,
                                               raylib::IsKeyPressed);
#else
    return raylib::IsKeyPressed(keycode);
#endif
}

AH_DEF bool input::is_key_pressed_repeat(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_key_pressed(keycode,
                                               raylib::IsKeyPressedRepeat);
#else
    return raylib::IsKeyPressedRepeat(keycode);
#endif
}

AH_DEF bool input::is_key_down(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_key_down(keycode, raylib::IsKeyDown);
#else
    return raylib::IsKeyDown(keycode);
#endif
}

AH_DEF bool input::peek_key_down(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::peek_key_down(keycode, raylib::IsKeyDown);
#else
    return raylib::IsKeyDown(keycode);
#endif
}

AH_DEF int input::get_char_pressed() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::get_char_pressed(raylib::GetCharPressed);
#else
    return raylib::GetCharPressed();
#endif
}

AH_DEF float input::get_mouse_wheel_move() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        auto w = testing::input_injector::consume_wheel();
        return w.y;
    }
#endif
    return raylib::GetMouseWheelMove();
}

AH_DEF input::MousePosition input::get_mouse_wheel_move_v() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        auto w = testing::input_injector::consume_wheel();
        return {w.x, w.y};
    }
#endif
    raylib::Vector2 v = raylib::GetMouseWheelMoveV();
    return {v.x, v.y};
}

AH_DEF WheelDeltaKind input::get_mouse_wheel_kind() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode)
        return testing::input_injector::consume_wheel_kind();
#endif
    return WheelDeltaKind::Notched;
}

AH_DEF float input::get_gamepad_axis_mvt(const GamepadID gamepad_id,
                                  const GamepadAxis axis) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::get_gamepad_axis(
        gamepad_id, axis, raylib::GetGamepadAxisMovement);
#else
    return raylib::GetGamepadAxisMovement(gamepad_id, axis);
#endif
}

AH_DEF bool input::is_gamepad_button_pressed(const GamepadID gamepad_id,
                                      const GamepadButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_gamepad_button_pressed(
        gamepad_id, button, raylib::IsGamepadButtonPressed);
#else
    return raylib::IsGamepadButtonPressed(gamepad_id, button);
#endif
}

AH_DEF bool input::is_gamepad_button_down(const GamepadID gamepad_id,
                                   const GamepadButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_gamepad_button_down(
        gamepad_id, button, raylib::IsGamepadButtonDown);
#else
    return raylib::IsGamepadButtonDown(gamepad_id, button);
#endif
}

AH_DEF std::string input::get_gamepad_name(const GamepadID gamepad_id) {
    const char *name = raylib::GetGamepadName(gamepad_id);
    return name ? name : "";
}

AH_DEF int input::get_gamepad_axis_count(const GamepadID gamepad_id) {
    return raylib::GetGamepadAxisCount(gamepad_id);
}

AH_DEF int input::get_gamepad_button_pressed() {
    return raylib::GetGamepadButtonPressed();
}

AH_DEF void input::draw_text(const std::string &text, const int x, const int y,
                      const int fontSize) {
    ::afterhours::draw_text(text.c_str(), static_cast<float>(x),
                            static_cast<float>(y),
                            static_cast<float>(fontSize), raylib::RED);
}

AH_DEF void input::set_gamepad_mappings(const std::string &data) {
    raylib::SetGamepadMappings(data.c_str());
}

AH_DEF void input::try_load_gamepad_mappings() {
    if (!raylib::FileExists("resources/gamecontrollerdb.txt")) return;
    char *data = raylib::LoadFileText("resources/gamecontrollerdb.txt");
    if (!data) return;
    int result = raylib::SetGamepadMappings(data);
    raylib::UnloadFileText(data);
    log_info("Loaded gamepad mappings ({} entries)", result);
}

AH_DEF std::string input::name_for_button(const GamepadButton input) {
    switch (input) {
        case raylib::GAMEPAD_BUTTON_LEFT_FACE_UP:
            return "D-Pad Up";
        case raylib::GAMEPAD_BUTTON_LEFT_FACE_RIGHT:
            return "D-Pad Right";
        case raylib::GAMEPAD_BUTTON_LEFT_FACE_DOWN:
            return "D-Pad Down";
        case raylib::GAMEPAD_BUTTON_LEFT_FACE_LEFT:
            return "D-Pad Left";
        case raylib::GAMEPAD_BUTTON_RIGHT_FACE_UP:
            return "PS3: Triangle, Xbox: Y";
        case raylib::GAMEPAD_BUTTON_RIGHT_FACE_RIGHT:
            return "PS3: Square, Xbox: X";
        case raylib::GAMEPAD_BUTTON_RIGHT_FACE_DOWN:
            return "PS3: Cross, Xbox: A";
        case raylib::GAMEPAD_BUTTON_RIGHT_FACE_LEFT:
            return "PS3: Circle, Xbox: B";
        case raylib::GAMEPAD_BUTTON_MIDDLE_LEFT:
            return "Select";
        case raylib::GAMEPAD_BUTTON_MIDDLE:
            return "PS3: PS, Xbox: XBOX";
        case raylib::GAMEPAD_BUTTON_MIDDLE_RIGHT:
            return "Start";
        default:
            return std::string(magic_enum::enum_name(input));
    }
}

AH_DEF std::string input::icon_for_button(const GamepadButton input) {
    switch (input) {
        case raylib::GAMEPAD_BUTTON_LEFT_FACE_UP:
            return "xbox_dpad_up";
        case raylib::GAMEPAD_BUTTON_LEFT_FACE_RIGHT:
            return "xbox_dpad_right";
        case raylib::GAMEPAD_BUTTON_LEFT_FACE_DOWN:
            return "xbox_dpad_down";
        case raylib::GAMEPAD_BUTTON_LEFT_FACE_LEFT:
            return "xbox_dpad_left";
        case raylib::GAMEPAD_BUTTON_RIGHT_FACE_UP:
            // return "PS3: Triangle, Xbox: Y";
            // TODO for now just use the xbox ones
            return "xbox_button_color_y";
        case raylib::GAMEPAD_BUTTON_RIGHT_FACE_LEFT:
            // return "PS3: Square, Xbox: X";
            return "xbox_button_color_x";
        case raylib::GAMEPAD_BUTTON_RIGHT_FACE_DOWN:
            // return "PS3: Cross, Xbox: A";
            return "xbox_button_color_a";
        case raylib::GAMEPAD_BUTTON_RIGHT_FACE_RIGHT:
            // return "PS3: Circle, Xbox: B";
            return "xbox_button_color_b";
        case raylib::GAMEPAD_BUTTON_MIDDLE_LEFT:
            return "xbox_button_view";
        case raylib::GAMEPAD_BUTTON_MIDDLE:
            return "xbox_guide";
        case raylib::GAMEPAD_BUTTON_MIDDLE_RIGHT:
            return "xbox_button_menu";
        default:
            log_warn("Missing icon for button {}",
                     magic_enum::enum_name(input));
            return std::string(magic_enum::enum_name(input));
    }
}

AH_DEF std::string input::icon_for_key(const int keycode) {
    // Direct cast, NOT magic_enum::enum_cast: magic_enum only scans the
    // [-128, 127] value range by default, so every raylib key above it
    // (ESCAPE=256, ENTER=257, arrows=262..265, F1=290, ...) failed the cast
    // and fell through to "". The switch below already enumerates the valid
    // values; an unknown keycode simply falls through to the "" at the end.
    const raylib::KeyboardKey key =
        static_cast<raylib::KeyboardKey>(keycode);
    switch (key) {
        case raylib::KEY_TAB:
            return "keyboard_tab";
        case raylib::KEY_LEFT_SHIFT:
            return "keyboard_shift";
        case raylib::KEY_BACKSPACE:
            return "keyboard_backspace";
        case raylib::KEY_LEFT_SUPER:
            // TODO add icon for mac?
            return "keyboard_win";
        case raylib::KEY_V:
            return "keyboard_v";
        case raylib::KEY_ENTER:
            return "keyboard_enter";
        case raylib::KEY_UP:
            return "keyboard_arrow_up";
        case raylib::KEY_DOWN:
            return "keyboard_arrow_down";
        case raylib::KEY_LEFT:
            return "keyboard_arrow_left";
        case raylib::KEY_RIGHT:
            return "keyboard_arrow_right";
        case raylib::KEY_W:
            return "keyboard_w";
        case raylib::KEY_S:
            return "keyboard_s";
        case raylib::KEY_SPACE:
            return "keyboard_space";
        case raylib::KEY_R:
            return "keyboard_r";
        case raylib::KEY_BACKSLASH:
            return "keyboard_slash_back";
        case raylib::KEY_L:
            return "keyboard_l";
        case raylib::KEY_EQUAL:
            return "keyboard_equals";
        case raylib::KEY_A:
            return "keyboard_a";
        case raylib::KEY_B:
            return "keyboard_b";
        case raylib::KEY_C:
            return "keyboard_c";
        case raylib::KEY_D:
            return "keyboard_d";
        case raylib::KEY_E:
            return "keyboard_e";
        case raylib::KEY_F:
            return "keyboard_f";
        case raylib::KEY_G:
            return "keyboard_g";
        case raylib::KEY_H:
            return "keyboard_h";
        case raylib::KEY_APOSTROPHE:
            return "keyboard_apostrophe";
        case raylib::KEY_COMMA:
            return "keyboard_comma";
        case raylib::KEY_MINUS:
            return "keyboard_minus";
        case raylib::KEY_PERIOD:
            return "keyboard_period";
        case raylib::KEY_SLASH:
            return "keyboard_slash";
        case raylib::KEY_ZERO:
            return "keyboard_zero";
        case raylib::KEY_ONE:
            return "keyboard_one";
        case raylib::KEY_TWO:
            return "keyboard_two";
        case raylib::KEY_THREE:
            return "keyboard_three";
        case raylib::KEY_FOUR:
            return "keyboard_four";
        case raylib::KEY_FIVE:
            return "keyboard_five";
        case raylib::KEY_SIX:
            return "keyboard_six";
        case raylib::KEY_SEVEN:
            return "keyboard_seven";
        case raylib::KEY_EIGHT:
            return "keyboard_eight";
        case raylib::KEY_NINE:
            return "keyboard_nine";
        case raylib::KEY_SEMICOLON:
            return "keyboard_semicolon";
        case raylib::KEY_I:
            return "keyboard_i";
        case raylib::KEY_J:
            return "keyboard_j";
        case raylib::KEY_K:
            return "keyboard_k";
        case raylib::KEY_M:
            return "keyboard_m";
        case raylib::KEY_N:
            return "keyboard_n";
        case raylib::KEY_O:
            return "keyboard_o";
        case raylib::KEY_P:
            return "keyboard_p";
        case raylib::KEY_Q:
            return "keyboard_q";
        case raylib::KEY_T:
            return "keyboard_t";
        case raylib::KEY_U:
            return "keyboard_u";
        case raylib::KEY_X:
            return "keyboard_x";
        case raylib::KEY_Y:
            return "keyboard_y";
        case raylib::KEY_Z:
            return "keyboard_z";
        case raylib::KEY_LEFT_BRACKET:
            return "keyboard_left_bracket";
        case raylib::KEY_RIGHT_BRACKET:
            return "keyboard_right_bracket";
        case raylib::KEY_GRAVE:
            return "keyboard_grave";
        case raylib::KEY_ESCAPE:
            return "keyboard_escape";
        case raylib::KEY_INSERT:
            return "keyboard_insert";
        case raylib::KEY_DELETE:
            return "keyboard_delete";
        case raylib::KEY_PAGE_UP:
            return "keyboard_page_up";
        case raylib::KEY_PAGE_DOWN:
            return "keyboard_page_down";
        case raylib::KEY_HOME:
            return "keyboard_home";
        case raylib::KEY_END:
            return "keyboard_end";
        case raylib::KEY_CAPS_LOCK:
            return "keyboard_caps_lock";
        case raylib::KEY_SCROLL_LOCK:
            return "keyboard_scroll_lock";
        case raylib::KEY_NUM_LOCK:
            return "keyboard_num_lock";
        case raylib::KEY_PRINT_SCREEN:
            return "keyboard_print_screen";
        case raylib::KEY_PAUSE:
            return "keyboard_pause";
        case raylib::KEY_F1:
            return "keyboard_f1";
        case raylib::KEY_F2:
            return "keyboard_f2";
        case raylib::KEY_F3:
            return "keyboard_f3";
        case raylib::KEY_F4:
            return "keyboard_f4";
        case raylib::KEY_F5:
            return "keyboard_f5";
        case raylib::KEY_F6:
            return "keyboard_f6";
        case raylib::KEY_F7:
            return "keyboard_f7";
        case raylib::KEY_F8:
            return "keyboard_f8";
        case raylib::KEY_F9:
            return "keyboard_f9";
        case raylib::KEY_F10:
            return "keyboard_f10";
        case raylib::KEY_F11:
            return "keyboard_f11";
        case raylib::KEY_F12:
            return "keyboard_f12";
        case raylib::KEY_LEFT_CONTROL:
            return "keyboard_left_control";
        case raylib::KEY_LEFT_ALT:
            return "keyboard_left_alt";
        case raylib::KEY_RIGHT_SHIFT:
            return "keyboard_right_shift";
        case raylib::KEY_RIGHT_CONTROL:
            return "keyboard_right_control";
        case raylib::KEY_RIGHT_ALT:
            return "keyboard_right_alt";
        case raylib::KEY_RIGHT_SUPER:
            return "keyboard_right_super";
        case raylib::KEY_KB_MENU:
            return "keyboard_kb_menu";
        case raylib::KEY_KP_0:
            return "keyboard_kp_0";
        case raylib::KEY_KP_1:
            return "keyboard_kp_1";
        case raylib::KEY_KP_2:
            return "keyboard_kp_2";
        case raylib::KEY_KP_3:
            return "keyboard_kp_3";
        case raylib::KEY_KP_4:
            return "keyboard_kp_4";
        case raylib::KEY_KP_5:
            return "keyboard_kp_5";
        case raylib::KEY_KP_6:
            return "keyboard_kp_6";
        case raylib::KEY_KP_7:
            return "keyboard_kp_7";
        case raylib::KEY_KP_8:
            return "keyboard_kp_8";
        case raylib::KEY_KP_9:
            return "keyboard_kp_9";
        case raylib::KEY_KP_DECIMAL:
            return "keyboard_kp_decimal";
        case raylib::KEY_KP_DIVIDE:
            return "keyboard_kp_divide";
        case raylib::KEY_KP_MULTIPLY:
            return "keyboard_kp_multiply";
        case raylib::KEY_KP_SUBTRACT:
            return "keyboard_kp_subtract";
        case raylib::KEY_KP_ADD:
            return "keyboard_kp_add";
        case raylib::KEY_KP_ENTER:
            return "keyboard_kp_enter";
        case raylib::KEY_KP_EQUAL:
            return "keyboard_kp_equal";
        case raylib::KEY_BACK:
            return "keyboard_back";
        case raylib::KEY_VOLUME_UP:
            return "keyboard_volume_up";
        case raylib::KEY_VOLUME_DOWN:
            return "keyboard_volume_down";
            // TODO figure out why this is the same as KEY_R
        case raylib::KEY_MENU:
            // Raylib 5.5 adds KEY_MENU (Android). Use same icon as KB menu.
            return "keyboard_kb_menu";
        case raylib::KEY_NULL:
            log_info("Passed in {} but wasnt able to parse it", keycode);
            break;
    }
    return "";
}

#elif defined(AFTER_HOURS_SOKOL)

// Sokol delegates to the MetalPlatformAPI input state.

// The backend hands back window space; the letterbox is applied here
// because backend.h cannot see window_manager. Same split as raylib.
AH_DEF input::MousePosition input::letterboxed_mouse_position() {
    auto p = graphics::MetalPlatformAPI::get_mouse_position();
    const Vector2Type mapped = window_manager::window_to_content(
        Vector2Type{p.x, p.y},
        graphics::MetalPlatformAPI::get_screen_width(),
        graphics::MetalPlatformAPI::get_screen_height());
    return {mapped.x, mapped.y};
}

AH_DEF input::MousePosition input::get_mouse_position() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::get_mouse_position<MousePosition>(
        []() { return letterboxed_mouse_position(); });
#else
    return letterboxed_mouse_position();
#endif
}

AH_DEF input::MousePosition input::get_mouse_delta() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        auto d = testing::input_injector::get_mouse_delta();
        return {d.x, d.y};
    }
#endif
    auto d = graphics::MetalPlatformAPI::get_mouse_delta();
    return {d.x, d.y};
}

AH_DEF bool input::is_mouse_button_up(const MouseButton btn) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return !is_mouse_button_down(btn);
#else
    return graphics::MetalPlatformAPI::is_mouse_button_up(btn);
#endif
}

AH_DEF bool input::is_mouse_button_down(const MouseButton btn) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_mouse_button_down(btn, [](int b) {
        return graphics::MetalPlatformAPI::is_mouse_button_down(b);
    });
#else
    return graphics::MetalPlatformAPI::is_mouse_button_down(btn);
#endif
}

AH_DEF bool input::is_mouse_button_pressed(const MouseButton btn) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_mouse_button_pressed(btn, [](int b) {
        return graphics::MetalPlatformAPI::is_mouse_button_pressed(b);
    });
#else
    return graphics::MetalPlatformAPI::is_mouse_button_pressed(btn);
#endif
}

AH_DEF bool input::is_mouse_button_released(const MouseButton btn) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_mouse_button_released(btn, [](int b) {
        return graphics::MetalPlatformAPI::is_mouse_button_released(b);
    });
#else
    return graphics::MetalPlatformAPI::is_mouse_button_released(btn);
#endif
}

AH_DEF float input::get_mouse_wheel_move() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        auto w = testing::input_injector::consume_wheel();
        return w.y;
    }
#endif
    return graphics::MetalPlatformAPI::get_mouse_wheel_move();
}

AH_DEF input::MousePosition input::get_mouse_wheel_move_v() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        auto w = testing::input_injector::consume_wheel();
        return {w.x, w.y};
    }
#endif
    auto v = graphics::MetalPlatformAPI::get_mouse_wheel_move_v();
    return {v.x, v.y};
}

AH_DEF WheelDeltaKind input::get_mouse_wheel_kind() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode)
        return testing::input_injector::consume_wheel_kind();
#endif
    return graphics::MetalPlatformAPI::get_mouse_wheel_precise()
               ? WheelDeltaKind::Precise
               : WheelDeltaKind::Notched;
}

AH_DEF int input::get_char_pressed() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::get_char_pressed(
        []() { return graphics::MetalPlatformAPI::get_char_pressed(); });
#else
    return graphics::MetalPlatformAPI::get_char_pressed();
#endif
}

AH_DEF bool input::is_key_pressed(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_key_pressed(keycode, [](int k) {
        return graphics::MetalPlatformAPI::is_key_pressed(k);
    });
#else
    return graphics::MetalPlatformAPI::is_key_pressed(keycode);
#endif
}

AH_DEF bool input::is_key_pressed_repeat(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_key_pressed(keycode, [](int k) {
        return graphics::MetalPlatformAPI::is_key_pressed_repeat(k);
    });
#else
    return graphics::MetalPlatformAPI::is_key_pressed_repeat(keycode);
#endif
}

AH_DEF bool input::is_key_down(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::is_key_down(keycode, [](int k) {
        return graphics::MetalPlatformAPI::is_key_down(k);
    });
#else
    return graphics::MetalPlatformAPI::is_key_down(keycode);
#endif
}

AH_DEF bool input::peek_key_down(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    return testing::test_input::peek_key_down(keycode, [](int k) {
        return graphics::MetalPlatformAPI::is_key_down(k);
    });
#else
    return graphics::MetalPlatformAPI::is_key_down(keycode);
#endif
}

// See the raylib arm: headless and E2E runs never report focus.
AH_DEF bool input::is_window_focused() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) return false;
#endif
    return graphics::MetalPlatformAPI::is_window_focused();
}

// Gamepad not yet supported on Metal — return safe defaults silently
// since the input system polls these every frame.
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
AH_DEF bool input::is_gamepad_available(const GamepadID id) {
    return testing::test_input::is_gamepad_available(
        id, [](int) { return false; });
}

AH_DEF float input::get_gamepad_axis_mvt(const GamepadID id,
                                  const GamepadAxis axis) {
    return testing::test_input::get_gamepad_axis(
        id, axis, [](int, int) { return 0.f; });
}

AH_DEF bool input::is_gamepad_button_pressed(const GamepadID id,
                                      const GamepadButton button) {
    return testing::test_input::is_gamepad_button_pressed(
        id, button.value, [](int, int) { return false; });
}

AH_DEF bool input::is_gamepad_button_down(const GamepadID id,
                                   const GamepadButton button) {
    return testing::test_input::is_gamepad_button_down(
        id, button.value, [](int, int) { return false; });
}
// sokol_app has no gamepad API; name/count/pressed report unavailable.
AH_DEF std::string input::get_gamepad_name(const GamepadID) { return ""; }

AH_DEF int input::get_gamepad_axis_count(const GamepadID) { return 0; }

AH_DEF int input::get_gamepad_button_pressed() { return -1; }
#else
AH_DEF bool input::is_gamepad_available(const GamepadID) { return false; }

AH_DEF float input::get_gamepad_axis_mvt(const GamepadID, const GamepadAxis) {
    return 0.f;
}

AH_DEF bool input::is_gamepad_button_pressed(const GamepadID,
                                      const GamepadButton) {
    return false;
}

AH_DEF bool input::is_gamepad_button_down(const GamepadID, const GamepadButton) {
    return false;
}

AH_DEF std::string input::get_gamepad_name(const GamepadID) { return ""; }

AH_DEF int input::get_gamepad_axis_count(const GamepadID) { return 0; }

AH_DEF int input::get_gamepad_button_pressed() { return -1; }
#endif

AH_DEF void input::draw_text(const std::string &, const int, const int,
                      const int) {
    log_error("@notimplemented draw_text");
}

AH_DEF void input::set_gamepad_mappings(const std::string &) {
    log_error("@notimplemented set_gamepad_mappings");
}

AH_DEF void input::try_load_gamepad_mappings() {
    log_warn("try_load_gamepad_mappings: no backend configured");
}

AH_DEF std::string input::name_for_button(const GamepadButton) {
    log_error("@notimplemented name_for_button");
    return "unknown";
}

AH_DEF std::string input::icon_for_button(const GamepadButton) {
    log_error("@notimplemented icon_for_button");
    return "unknown";
}

AH_DEF std::string input::icon_for_key(const int) {
    log_error("@notimplemented icon_for_key");
    return "unknown";
}

#else

// No backend: all stubs return defaults.

// TODO good luck ;)
AH_DEF input::MousePosition input::get_mouse_position() {
    log_error("@notimplemented get_mouse_position");
    return {0, 0};
}

AH_DEF input::MousePosition input::get_mouse_delta() {
    log_error("@notimplemented get_mouse_delta");
    return {0, 0};
}

AH_DEF bool input::is_mouse_button_up(const MouseButton) {
    log_error("@notimplemented is_mouse_button_up");
    return false;
}

AH_DEF bool input::is_mouse_button_down(const MouseButton) {
    log_error("@notimplemented is_mouse_button_down");
    return false;
}

AH_DEF bool input::is_mouse_button_pressed(const MouseButton button) {
    return mouse_button_pressed_from_edges(button);
}

AH_DEF bool input::is_mouse_button_released(const MouseButton) {
    log_error("@notimplemented is_mouse_button_released");
    return false;
}

AH_DEF float input::get_mouse_wheel_move() {
    log_error("@notimplemented get_mouse_wheel_move");
    return 0.f;
}

AH_DEF input::MousePosition input::get_mouse_wheel_move_v() {
    log_error("@notimplemented get_mouse_wheel_move_v");
    return {0, 0};
}

AH_DEF WheelDeltaKind input::get_mouse_wheel_kind() {
    return WheelDeltaKind::Notched;
}

AH_DEF int input::get_char_pressed() {
    log_error("@notimplemented get_char_pressed");
    return 0;
}

AH_DEF bool input::is_key_pressed(const KeyCode) {
    log_error("@notimplemented is_key_pressed");
    return false;
}

AH_DEF bool input::is_key_pressed_repeat(const KeyCode) {
    warn_once(0, "@notimplemented is_key_pressed_repeat on this "
                 "backend (no raylib/sokol)");
    return false;
}

AH_DEF bool input::is_key_down(const KeyCode) {
    log_error("@notimplemented is_key_down");
    return false;
}

AH_DEF bool input::peek_key_down(const KeyCode) { return false; }

AH_DEF bool input::is_gamepad_available(const GamepadID) {
    log_error("@notimplemented is_gamepad_available");
    return false;
}
// No window to focus, and the layered system polls this every frame.
AH_DEF bool input::is_window_focused() { return false; }

AH_DEF float input::get_gamepad_axis_mvt(const GamepadID, const GamepadAxis) {
    log_error("@notimplemented get_gamepad_axis_mvt");
    return 0.f;
}

AH_DEF bool input::is_gamepad_button_pressed(const GamepadID,
                                      const GamepadButton) {
    log_error("@notimplemented is_gamepad_button_pressed");
    return false;
}

AH_DEF bool input::is_gamepad_button_down(const GamepadID, const GamepadButton) {
    log_error("@notimplemented is_gamepad_button_down");
    return false;
}

AH_DEF std::string input::get_gamepad_name(const GamepadID) { return ""; }

AH_DEF int input::get_gamepad_axis_count(const GamepadID) { return 0; }

AH_DEF int input::get_gamepad_button_pressed() { return -1; }

AH_DEF void input::draw_text(const std::string &, const int, const int,
                      const int) {
    log_error("@notimplemented draw_text");
}

AH_DEF void input::set_gamepad_mappings(const std::string &) {
    log_error("@notimplemented set_gamepad_mappings");
}

AH_DEF void input::try_load_gamepad_mappings() {
    log_warn("try_load_gamepad_mappings: gamepad mappings not supported on Metal backend");
}

AH_DEF std::string input::name_for_button(const GamepadButton) {
    log_error("@notimplemented name_for_button");
    return "unknown";
}

AH_DEF std::string input::icon_for_button(const GamepadButton) {
    log_error("@notimplemented icon_for_button");
    return "unknown";
}

AH_DEF std::string input::icon_for_key(const int) {
    log_error("@notimplemented icon_for_key");
    return "unknown";
}

#endif

AH_DEF float input::get_pinch_delta() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        return testing::input_injector::consume_pinch();
    }
#endif
    return gestures::consume_pinch_delta();
}

AH_DEF bool input::is_pinching() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        return testing::input_injector::is_pinching();
    }
#endif
    return gestures::is_pinching();
}

AH_DEF gestures::Availability input::gesture_availability() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    if (testing::test_input::detail::test_mode) {
        return gestures::Availability::Available;
    }
#endif
    return gestures::gesture_availability();
}

} // namespace afterhours

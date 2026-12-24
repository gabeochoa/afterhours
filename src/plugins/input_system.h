
#pragma once
#include <algorithm>
#include <array>

#include <cmath>
#include <cstdint>
#include <algorithm>
#include <map>
#include <variant>
#include "../../vendor/magic_enum/magic_enum.hpp"

#include "../core/base_component.h"
#include "../core/entity_query.h"
#include "key_codes.h"
#include "wheel_delta.h"
#include "../core/system.h"
#include "../developer.h"
#include "../drawing_helpers.h"
#include "../gestures_macos.h"
#include "window_manager.h"

#ifdef AFTER_HOURS_SOKOL
#include "../backends/sokol/backend.h"
#endif

#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
#include "e2e_testing/test_input.h"
#endif

namespace afterhours {

struct input : developer::Plugin {
    static constexpr float DEADZONE = 0.25f;
    static constexpr float MOUSE_DELTA_SCALE = 40.f;
    static constexpr int MAX_GAMEPAD_ID = 8;
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    static_assert(testing::input_injector::GAMEPAD_COUNT == MAX_GAMEPAD_ID);
#endif

    struct ProvidesInputConfig : BaseComponent {
        float gamepad_deadzone = DEADZONE;
        // Pixels of mouse movement that count as a full-strength action, so a
        // mouse axis reports roughly what a gamepad stick at full tilt does.
        // Without it the two mediums report different units through the same
        // float and anything comparing them is wrong.
        float mouse_delta_scale = MOUSE_DELTA_SCALE;
    };

    using MouseButton = int;

    static constexpr int MAX_MOUSE_BUTTONS = 8;

    // Per-frame mouse press edges, shared with the graphics API (see
    // mouse_edges.h for what a frame is). The first reader of a frame
    // samples the buttons, so a fixed tick, a system that runs before
    // InputSystem, a second SystemManager, and a manual tick_all loop
    // all see the same press instead of a silent false.
    using MouseButtonEdgeState = mouse_edges::MouseButtonEdgeState;

    static std::uint64_t mouse_button_frame() { return mouse_edges::frame(); }

    static void advance_mouse_button_frame(const std::uint64_t frame) {
        mouse_edges::advance_to(frame);
    }

    // Sample every mouse button's down-state for `frame`, unless this
    // frame already has a sample. InputSystem and LayeredInputSystem
    // call the no-argument form at the start of their tick, and readers
    // sample lazily if they get there first. Sampling goes through
    // is_mouse_button_down, so in E2E test mode buttons 0-2 read the
    // injector and buttons 3-7 read false instead of leaking the real
    // mouse. A caller numbering frames on its own clock while a
    // SystemManager also runs can't stamp a frame nobody reads, because
    // advance_to only ever moves the shared clock forward.
    static void update_mouse_button_edges(const std::uint64_t frame) {
        mouse_edges::advance_to(frame);
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
        mouse_edges::ensure_sampled(
            [](int button) { return is_mouse_button_down(button); });
#else
        mouse_edges::ensure_sampled([](int) { return false; });
#endif
    }

    static void update_mouse_button_edges() {
        update_mouse_button_edges(mouse_button_frame());
    }

    // Drop the latched sample so the next reader resamples. For tests
    // and for mode switches that must not inherit a press from before
    // them.
    static void reset_mouse_button_edges() {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
        mouse_edges::reset(
            [](int button) { return is_mouse_button_down(button); });
#else
        mouse_edges::reset([](int) { return false; });
#endif
    }

   private:
    static bool mouse_button_pressed_from_edges(const MouseButton button) {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
        return mouse_edges::pressed(
            button, [](int b) { return is_mouse_button_down(b); });
#else
        return mouse_edges::pressed(button, [](int) { return false; });
#endif
    }

   public:

#ifdef AFTER_HOURS_USE_RAYLIB
    using MousePosition = raylib::Vector2;
    using KeyCode = int;
    using GamepadID = int;
    using GamepadAxis = raylib::GamepadAxis;
    using GamepadButton = raylib::GamepadButton;

    static MousePosition get_mouse_position() {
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
    static MousePosition get_mouse_delta() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) {
            auto d = testing::input_injector::get_mouse_delta();
            return {d.x, d.y};
        }
#endif
        raylib::Vector2 v = raylib::GetMouseDelta();
        return {v.x, v.y};
    }

    static bool is_mouse_button_up(const MouseButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_mouse_button_up(
            button, [](int b) { return raylib::IsMouseButtonUp(b); });
#else
        return raylib::IsMouseButtonUp(button);
#endif
    }

    static bool is_mouse_button_down(const MouseButton button) {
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
    static bool is_mouse_button_pressed(const MouseButton button) {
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
    static bool is_mouse_button_released(const MouseButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_mouse_button_released(
            button, [](int b) { return raylib::IsMouseButtonReleased(b); });
#else
        return raylib::IsMouseButtonReleased(button);
#endif
    }
    static bool is_gamepad_available(const GamepadID id) {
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
    static bool is_window_focused() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) return false;
#endif
        return raylib::IsWindowFocused();
    }
    static bool is_key_pressed(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_key_pressed(keycode,
                                                   raylib::IsKeyPressed);
#else
        return raylib::IsKeyPressed(keycode);
#endif
    }
    static bool is_key_pressed_repeat(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_key_pressed(keycode,
                                                   raylib::IsKeyPressedRepeat);
#else
        return raylib::IsKeyPressedRepeat(keycode);
#endif
    }
    static bool is_key_down(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_key_down(keycode, raylib::IsKeyDown);
#else
        return raylib::IsKeyDown(keycode);
#endif
    }
    static bool peek_key_down(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::peek_key_down(keycode, raylib::IsKeyDown);
#else
        return raylib::IsKeyDown(keycode);
#endif
    }
    static int get_char_pressed() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::get_char_pressed(raylib::GetCharPressed);
#else
        return raylib::GetCharPressed();
#endif
    }
    static float get_mouse_wheel_move() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) {
            auto w = testing::input_injector::consume_wheel();
            return w.y;
        }
#endif
        return raylib::GetMouseWheelMove();
    }
    static MousePosition get_mouse_wheel_move_v() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) {
            auto w = testing::input_injector::consume_wheel();
            return {w.x, w.y};
        }
#endif
        raylib::Vector2 v = raylib::GetMouseWheelMoveV();
        return {v.x, v.y};
    }
    static WheelDeltaKind get_mouse_wheel_kind() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode)
            return testing::input_injector::consume_wheel_kind();
#endif
        return WheelDeltaKind::Notched;
    }
    static float get_gamepad_axis_mvt(const GamepadID gamepad_id,
                                      const GamepadAxis axis) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::get_gamepad_axis(
            gamepad_id, axis, raylib::GetGamepadAxisMovement);
#else
        return raylib::GetGamepadAxisMovement(gamepad_id, axis);
#endif
    }
    static bool is_gamepad_button_pressed(const GamepadID gamepad_id,
                                          const GamepadButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_gamepad_button_pressed(
            gamepad_id, button, raylib::IsGamepadButtonPressed);
#else
        return raylib::IsGamepadButtonPressed(gamepad_id, button);
#endif
    }
    static bool is_gamepad_button_down(const GamepadID gamepad_id,
                                       const GamepadButton button) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_gamepad_button_down(
            gamepad_id, button, raylib::IsGamepadButtonDown);
#else
        return raylib::IsGamepadButtonDown(gamepad_id, button);
#endif
    }

    static std::string get_gamepad_name(const GamepadID gamepad_id) {
        const char *name = raylib::GetGamepadName(gamepad_id);
        return name ? name : "";
    }
    static int get_gamepad_axis_count(const GamepadID gamepad_id) {
        return raylib::GetGamepadAxisCount(gamepad_id);
    }
    static int get_gamepad_button_pressed() {
        return raylib::GetGamepadButtonPressed();
    }

    static void draw_text(const std::string &text, const int x, const int y,
                          const int fontSize) {
        ::afterhours::draw_text(text.c_str(), static_cast<float>(x),
                                static_cast<float>(y),
                                static_cast<float>(fontSize), raylib::RED);
    }

    static void set_gamepad_mappings(const std::string &data) {
        raylib::SetGamepadMappings(data.c_str());
    }

    static void try_load_gamepad_mappings() {
        if (!raylib::FileExists("resources/gamecontrollerdb.txt")) return;
        char *data = raylib::LoadFileText("resources/gamecontrollerdb.txt");
        if (!data) return;
        int result = raylib::SetGamepadMappings(data);
        raylib::UnloadFileText(data);
        log_info("Loaded gamepad mappings ({} entries)", result);
    }

    static std::string name_for_button(const GamepadButton input) {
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

    static std::string icon_for_button(const GamepadButton input) {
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

    static std::string icon_for_key(const int keycode) {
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
    // ── Sokol backend — delegates to MetalPlatformAPI input state ──
    using MousePosition = MyVec2;
    using KeyCode = int;
    using GamepadID = int;
    using GamepadAxis = int;

    // GamepadButton must be a distinct type (not int) so that
    // AnyInput = variant<KeyCode, GamepadAxisWithDir, GamepadButton>
    // doesn't have duplicate int alternatives.
    struct GamepadButton {
        int value = 0;
        GamepadButton() = default;
        explicit GamepadButton(int v) : value(v) {}
        bool operator==(const GamepadButton &) const = default;
    };

    // The backend hands back window space; the letterbox is applied here
    // because backend.h cannot see window_manager. Same split as raylib.
    static MousePosition letterboxed_mouse_position() {
        auto p = graphics::MetalPlatformAPI::get_mouse_position();
        const Vector2Type mapped = window_manager::window_to_content(
            Vector2Type{p.x, p.y},
            graphics::MetalPlatformAPI::get_screen_width(),
            graphics::MetalPlatformAPI::get_screen_height());
        return {mapped.x, mapped.y};
    }

    static MousePosition get_mouse_position() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::get_mouse_position<MousePosition>(
            []() { return letterboxed_mouse_position(); });
#else
        return letterboxed_mouse_position();
#endif
    }
    static MousePosition get_mouse_delta() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) {
            auto d = testing::input_injector::get_mouse_delta();
            return {d.x, d.y};
        }
#endif
        auto d = graphics::MetalPlatformAPI::get_mouse_delta();
        return {d.x, d.y};
    }
    static bool is_mouse_button_up(const MouseButton btn) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return !is_mouse_button_down(btn);
#else
        return graphics::MetalPlatformAPI::is_mouse_button_up(btn);
#endif
    }
    static bool is_mouse_button_down(const MouseButton btn) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_mouse_button_down(btn, [](int b) {
            return graphics::MetalPlatformAPI::is_mouse_button_down(b);
        });
#else
        return graphics::MetalPlatformAPI::is_mouse_button_down(btn);
#endif
    }
    static bool is_mouse_button_pressed(const MouseButton btn) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_mouse_button_pressed(btn, [](int b) {
            return graphics::MetalPlatformAPI::is_mouse_button_pressed(b);
        });
#else
        return graphics::MetalPlatformAPI::is_mouse_button_pressed(btn);
#endif
    }
    static bool is_mouse_button_released(const MouseButton btn) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_mouse_button_released(btn, [](int b) {
            return graphics::MetalPlatformAPI::is_mouse_button_released(b);
        });
#else
        return graphics::MetalPlatformAPI::is_mouse_button_released(btn);
#endif
    }
    static float get_mouse_wheel_move() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) {
            auto w = testing::input_injector::consume_wheel();
            return w.y;
        }
#endif
        return graphics::MetalPlatformAPI::get_mouse_wheel_move();
    }
    static MousePosition get_mouse_wheel_move_v() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) {
            auto w = testing::input_injector::consume_wheel();
            return {w.x, w.y};
        }
#endif
        auto v = graphics::MetalPlatformAPI::get_mouse_wheel_move_v();
        return {v.x, v.y};
    }
    static WheelDeltaKind get_mouse_wheel_kind() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode)
            return testing::input_injector::consume_wheel_kind();
#endif
        return graphics::MetalPlatformAPI::get_mouse_wheel_precise()
                   ? WheelDeltaKind::Precise
                   : WheelDeltaKind::Notched;
    }
    static int get_char_pressed() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::get_char_pressed(
            []() { return graphics::MetalPlatformAPI::get_char_pressed(); });
#else
        return graphics::MetalPlatformAPI::get_char_pressed();
#endif
    }
    static bool is_key_pressed(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_key_pressed(keycode, [](int k) {
            return graphics::MetalPlatformAPI::is_key_pressed(k);
        });
#else
        return graphics::MetalPlatformAPI::is_key_pressed(keycode);
#endif
    }
    static bool is_key_pressed_repeat(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_key_pressed(keycode, [](int k) {
            return graphics::MetalPlatformAPI::is_key_pressed_repeat(k);
        });
#else
        return graphics::MetalPlatformAPI::is_key_pressed_repeat(keycode);
#endif
    }
    static bool is_key_down(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::is_key_down(keycode, [](int k) {
            return graphics::MetalPlatformAPI::is_key_down(k);
        });
#else
        return graphics::MetalPlatformAPI::is_key_down(keycode);
#endif
    }
    static bool peek_key_down(const KeyCode keycode) {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        return testing::test_input::peek_key_down(keycode, [](int k) {
            return graphics::MetalPlatformAPI::is_key_down(k);
        });
#else
        return graphics::MetalPlatformAPI::is_key_down(keycode);
#endif
    }

    // See the raylib arm: headless and E2E runs never report focus.
    static bool is_window_focused() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) return false;
#endif
        return graphics::MetalPlatformAPI::is_window_focused();
    }

    // Gamepad not yet supported on Metal — return safe defaults silently
    // since the input system polls these every frame.
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    static bool is_gamepad_available(const GamepadID id) {
        return testing::test_input::is_gamepad_available(
            id, [](int) { return false; });
    }
    static float get_gamepad_axis_mvt(const GamepadID id,
                                      const GamepadAxis axis) {
        return testing::test_input::get_gamepad_axis(
            id, axis, [](int, int) { return 0.f; });
    }
    static bool is_gamepad_button_pressed(const GamepadID id,
                                          const GamepadButton button) {
        return testing::test_input::is_gamepad_button_pressed(
            id, button.value, [](int, int) { return false; });
    }
    static bool is_gamepad_button_down(const GamepadID id,
                                       const GamepadButton button) {
        return testing::test_input::is_gamepad_button_down(
            id, button.value, [](int, int) { return false; });
    }
    // sokol_app has no gamepad API; name/count/pressed report unavailable.
    static std::string get_gamepad_name(const GamepadID) { return ""; }
    static int get_gamepad_axis_count(const GamepadID) { return 0; }
    static int get_gamepad_button_pressed() { return -1; }
#else
    static bool is_gamepad_available(const GamepadID) { return false; }
    static float get_gamepad_axis_mvt(const GamepadID, const GamepadAxis) {
        return 0.f;
    }
    static bool is_gamepad_button_pressed(const GamepadID,
                                          const GamepadButton) {
        return false;
    }
    static bool is_gamepad_button_down(const GamepadID, const GamepadButton) {
        return false;
    }
    static std::string get_gamepad_name(const GamepadID) { return ""; }
    static int get_gamepad_axis_count(const GamepadID) { return 0; }
    static int get_gamepad_button_pressed() { return -1; }
#endif

    static void draw_text(const std::string &, const int, const int,
                          const int) {
        log_error("@notimplemented draw_text");
    }
    static void set_gamepad_mappings(const std::string &) {
        log_error("@notimplemented set_gamepad_mappings");
    }
    static void try_load_gamepad_mappings() {
        log_warn("try_load_gamepad_mappings: no backend configured");
    }
    static std::string name_for_button(const GamepadButton) {
        log_error("@notimplemented name_for_button");
        return "unknown";
    }
    static std::string icon_for_button(const GamepadButton) {
        log_error("@notimplemented icon_for_button");
        return "unknown";
    }
    static std::string icon_for_key(const int) {
        log_error("@notimplemented icon_for_key");
        return "unknown";
    }

#else
    // ── No backend — all stubs return defaults ──
    using MousePosition = MyVec2;
    using KeyCode = int;
    using GamepadID = int;
    using GamepadAxis = int;

    // GamepadButton must be a distinct type (not int) so that
    // AnyInput = variant<KeyCode, GamepadAxisWithDir, GamepadButton>
    // doesn't have duplicate int alternatives.
    struct GamepadButton {
        int value = 0;
        GamepadButton() = default;
        explicit GamepadButton(int v) : value(v) {}
        bool operator==(const GamepadButton &) const = default;
    };

    // TODO good luck ;)
    static MousePosition get_mouse_position() {
        log_error("@notimplemented get_mouse_position");
        return {0, 0};
    }
    static MousePosition get_mouse_delta() {
        log_error("@notimplemented get_mouse_delta");
        return {0, 0};
    }
    static bool is_mouse_button_up(const MouseButton) {
        log_error("@notimplemented is_mouse_button_up");
        return false;
    }
    static bool is_mouse_button_down(const MouseButton) {
        log_error("@notimplemented is_mouse_button_down");
        return false;
    }
    static bool is_mouse_button_pressed(const MouseButton button) {
        return mouse_button_pressed_from_edges(button);
    }
    static bool is_mouse_button_released(const MouseButton) {
        log_error("@notimplemented is_mouse_button_released");
        return false;
    }
    static float get_mouse_wheel_move() {
        log_error("@notimplemented get_mouse_wheel_move");
        return 0.f;
    }
    static MousePosition get_mouse_wheel_move_v() {
        log_error("@notimplemented get_mouse_wheel_move_v");
        return {0, 0};
    }
    static WheelDeltaKind get_mouse_wheel_kind() {
        return WheelDeltaKind::Notched;
    }
    static int get_char_pressed() {
        log_error("@notimplemented get_char_pressed");
        return 0;
    }
    static bool is_key_pressed(const KeyCode) {
        log_error("@notimplemented is_key_pressed");
        return false;
    }
    static bool is_key_pressed_repeat(const KeyCode) {
        warn_once(0, "@notimplemented is_key_pressed_repeat on this "
                     "backend (no raylib/sokol)");
        return false;
    }
    static bool is_key_down(const KeyCode) {
        log_error("@notimplemented is_key_down");
        return false;
    }
    static bool peek_key_down(const KeyCode) { return false; }
    static bool is_gamepad_available(const GamepadID) {
        log_error("@notimplemented is_gamepad_available");
        return false;
    }
    // No window to focus, and the layered system polls this every frame.
    static bool is_window_focused() { return false; }
    static float get_gamepad_axis_mvt(const GamepadID, const GamepadAxis) {
        log_error("@notimplemented get_gamepad_axis_mvt");
        return 0.f;
    }
    static bool is_gamepad_button_pressed(const GamepadID,
                                          const GamepadButton) {
        log_error("@notimplemented is_gamepad_button_pressed");
        return false;
    }
    static bool is_gamepad_button_down(const GamepadID, const GamepadButton) {
        log_error("@notimplemented is_gamepad_button_down");
        return false;
    }
    static std::string get_gamepad_name(const GamepadID) { return ""; }
    static int get_gamepad_axis_count(const GamepadID) { return 0; }
    static int get_gamepad_button_pressed() { return -1; }
    static void draw_text(const std::string &, const int, const int,
                          const int) {
        log_error("@notimplemented draw_text");
    }
    static void set_gamepad_mappings(const std::string &) {
        log_error("@notimplemented set_gamepad_mappings");
    }
    static void try_load_gamepad_mappings() {
        log_warn("try_load_gamepad_mappings: gamepad mappings not supported on Metal backend");
    }
    static std::string name_for_button(const GamepadButton) {
        log_error("@notimplemented name_for_button");
        return "unknown";
    }
    static std::string icon_for_button(const GamepadButton) {
        log_error("@notimplemented icon_for_button");
        return "unknown";
    }
    static std::string icon_for_key(const int) {
        log_error("@notimplemented icon_for_key");
        return "unknown";
    }
#endif

    // ── Trackpad pinch ─────────────────────────────────────────────────────
    // Outside the backend arms on purpose: the gesture is read from a local
    // NSEvent monitor that is app-wide, so raylib and sokol/Metal both get it
    // from the same place, and every other platform reads the zero that
    // gestures:: already returns. No @notimplemented arm -- a machine with no
    // trackpad is not an error, it just never pinches.

    /// Magnification since the previous frame; 0 when no pinch is active.
    /// +0.01 means "grow by 1%", matching NSEvent.magnification. A delta rather
    /// than a cumulative scale so callers compose it (`zoom *= 1 + delta`)
    /// without tracking gesture boundaries.
    static float get_pinch_delta() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) {
            return testing::input_injector::consume_pinch();
        }
#endif
        return gestures::consume_pinch_delta();
    }

    /// Whether a pinch is mid-gesture. Useful to anchor the zoom where the
    /// gesture began, and to suppress momentum scroll while it is live.
    static bool is_pinching() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) {
            return testing::input_injector::is_pinching();
        }
#endif
        return gestures::is_pinching();
    }

    static gestures::Availability gesture_availability() {
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        if (testing::test_input::detail::test_mode) {
            return gestures::Availability::Available;
        }
#endif
        return gestures::gesture_availability();
    }

    enum struct DeviceMedium {
        None,
        Keyboard,
        GamepadButton,
        GamepadAxis,
        MouseAxis,
    };

    struct ActionDone {
        DeviceMedium medium;
        GamepadID id;
        int action;
        float amount_pressed;
        float length_pressed;
        KeyCode matched_key = 0;
        uint8_t required_modifiers = 0;
        bool has_explicit_modifiers = false;

        ActionDone() = default;
        ActionDone(const ActionDone &) = default;
        ActionDone(ActionDone &&) = default;
        ActionDone &operator=(const ActionDone &) = default;
        ActionDone &operator=(ActionDone &&) = default;

        ActionDone(DeviceMedium m, GamepadID i, int a, float amount,
                   float length, KeyCode key = 0, uint8_t mods = 0,
                   bool explicit_mods = false)
            : medium(m),
              id(i),
              action(a),
              amount_pressed(amount),
              length_pressed(length),
              matched_key(key),
              required_modifiers(mods),
              has_explicit_modifiers(explicit_mods) {}
    };

    using ActionDoneInputAction = ActionDone;

    struct KeyChord {
        KeyCode key = 0;
        uint8_t required_modifiers = 0;
        bool has_explicit_modifiers = false;

        static constexpr uint8_t MOD_SHIFT = 1;
        static constexpr uint8_t MOD_CTRL  = 2;
        static constexpr uint8_t MOD_ALT   = 4;
        static constexpr uint8_t MOD_SUPER = 8;

        KeyChord() = default;
        // NOLINTNEXTLINE(google-explicit-constructor)
        KeyChord(KeyCode k)
            : key(k), required_modifiers(0), has_explicit_modifiers(false) {}
        KeyChord(KeyCode k, uint8_t mods)
            : key(k), required_modifiers(mods), has_explicit_modifiers(true) {}
        bool operator==(const KeyChord &) const = default;
    };

    static uint8_t get_current_modifiers() {
        uint8_t mods = 0;
        if (is_key_down(keys::LEFT_SHIFT) || is_key_down(keys::RIGHT_SHIFT))
            mods |= KeyChord::MOD_SHIFT;
        if (is_key_down(keys::LEFT_CONTROL) || is_key_down(keys::RIGHT_CONTROL))
            mods |= KeyChord::MOD_CTRL;
        if (is_key_down(keys::LEFT_ALT) || is_key_down(keys::RIGHT_ALT))
            mods |= KeyChord::MOD_ALT;
        if (is_key_down(keys::LEFT_SUPER) || is_key_down(keys::RIGHT_SUPER))
            mods |= KeyChord::MOD_SUPER;
        return mods;
    }

    template <typename KeyCheckFn>
    static uint8_t modifiers_from(KeyCheckFn key_check) {
        uint8_t mods = 0;
        if (key_check(keys::LEFT_SHIFT) || key_check(keys::RIGHT_SHIFT))
            mods |= KeyChord::MOD_SHIFT;
        if (key_check(keys::LEFT_CONTROL) || key_check(keys::RIGHT_CONTROL))
            mods |= KeyChord::MOD_CTRL;
        if (key_check(keys::LEFT_ALT) || key_check(keys::RIGHT_ALT))
            mods |= KeyChord::MOD_ALT;
        if (key_check(keys::LEFT_SUPER) || key_check(keys::RIGHT_SUPER))
            mods |= KeyChord::MOD_SUPER;
        return mods;
    }

    struct GamepadAxisWithDir {
        GamepadAxis axis;
        int dir = -1;
        bool operator==(const GamepadAxisWithDir &) const = default;
    };

    enum struct MouseAxis { X, Y };

    struct MouseAxisWithDir {
        MouseAxis axis;
        int dir = -1;
        bool operator==(const MouseAxisWithDir &) const = default;
    };

    using AnyInput =
        std::variant<KeyChord, GamepadAxisWithDir, GamepadButton, MouseAxisWithDir>;
    using ValidInputs = std::vector<AnyInput>;

    static float visit_key(const int keycode) {
        return is_key_pressed(keycode) ? 1.f : 0.f;
    }
    static float visit_key_down(const int keycode) {
        return is_key_down(keycode) ? 1.f : 0.f;
    }

    static float visit_axis(const GamepadID id,
                            const GamepadAxisWithDir axis_with_dir) {
        // Note: this one is a bit more complex because we have to check if you
        // are pushing in the right direction while also checking the magnitude
        const float mvt = get_gamepad_axis_mvt(id, axis_with_dir.axis);
        float deadzone = DEADZONE;
        if (const auto *cfg = EntityHelper::get_singleton_cmp<ProvidesInputConfig>())
            deadzone = cfg->gamepad_deadzone;
        if (util::sgn(mvt) == axis_with_dir.dir && abs(mvt) > deadzone) {
            return abs(mvt);
        }
        return 0.f;
    }

    // Normalised against mouse_delta_scale so a mouse axis and a stick report
    // the same units. Clamped, because a fast flick is not more than full.
    static float visit_mouse_axis(const MouseAxisWithDir axis_with_dir) {
        const auto d = get_mouse_delta();
        const float raw = axis_with_dir.axis == MouseAxis::X ? d.x : d.y;
        if (raw == 0.f || util::sgn(raw) != axis_with_dir.dir)
            return 0.f;
        float scale = MOUSE_DELTA_SCALE;
        if (const auto *cfg = EntityHelper::get_singleton_cmp<ProvidesInputConfig>())
            scale = cfg->mouse_delta_scale;
        if (scale <= 0.f)
            return 0.f;
        return std::min(1.f, std::abs(raw) / scale);
    }

    static float visit_button(const GamepadID id, const GamepadButton button) {
        return is_gamepad_button_pressed(id, button) ? 1.f : 0.f;
    }

    static float visit_button_down(const GamepadID id,
                                   const GamepadButton button) {
        return is_gamepad_button_down(id, button) ? 1.f : 0.f;
    }

    enum class Device { KeyboardMouse, Gamepad };

    struct BindingActivity {
        bool keyboard = false;
        bool gamepad_button = false;
        std::uint8_t gamepad_axes = 0;
    };

    class DeviceActivity {
     public:
        Device preferred() const { return preferred_; }
        void begin_frame() {
            keyboard_ = gamepad_button_ = false;
            axes_.fill(0);
        }
        void observe(GamepadID id, BindingActivity activity) {
            keyboard_ |= activity.keyboard;
            gamepad_button_ |= activity.gamepad_button;
            if (id < 0 || static_cast<std::size_t>(id) >= axes_.size()) return;
            axes_[id] |= activity.gamepad_axes;
        }
        void end_frame(bool pointer_down = false) {
            const bool pointer_pressed = pointer_down && !pointer_was_down_;
            pointer_was_down_ = pointer_down;
            bool new_axis = false;
            for (std::size_t i = 0; i < axes_.size(); ++i)
                new_axis |= (axes_[i] & ~previous_axes_[i]) != 0;
            previous_axes_ = axes_;
            if (keyboard_ || pointer_pressed) { preferred_ = Device::KeyboardMouse; return; }
            if (gamepad_button_ || new_axis) preferred_ = Device::Gamepad;
        }
     private:
        Device preferred_ = Device::KeyboardMouse;
        bool keyboard_ = false, gamepad_button_ = false, pointer_was_down_ = false;
        std::array<std::uint8_t, MAX_GAMEPAD_ID> axes_{}, previous_axes_{};
    };

    class AxisEdges {
     public:
        void update(int max_gamepad) {
            previous = held;
            held.fill(0);
            const int ids = max_gamepad < 0 ? 0 : std::min(max_gamepad, MAX_GAMEPAD_ID - 1) + 1;
            bool available = false;
            for (int flat = 0; flat < ids * AXIS_COUNT * 2; ++flat) {
                const int id = flat / (AXIS_COUNT * 2);
                const int b = flat % (AXIS_COUNT * 2);
                if (b == 0) available = is_gamepad_available(id);
                if (!available) continue;
                const int axis = b / 2;
                const int dir = (b % 2) ? 1 : -1;
                if (visit_axis(id, {static_cast<GamepadAxis>(axis), dir}) > 0.f)
                    held[static_cast<std::size_t>(id)] |= bit(axis, dir);
            }
        }
        bool pressed(GamepadID id, GamepadAxisWithDir a) const {
            const int axis = static_cast<int>(a.axis);
            // TODO: compile-time id bound if GamepadID gains a range type.
            if (id < 0 || id >= MAX_GAMEPAD_ID || axis < 0 || axis >= AXIS_COUNT) return false;
            const std::uint16_t b = bit(axis, a.dir);
            const auto i = static_cast<std::size_t>(id);
            return (held[i] & b) && !(previous[i] & b);
        }
     private:
        static constexpr int AXIS_COUNT = 6;
        static std::uint16_t bit(int axis, int dir) {
            return static_cast<std::uint16_t>(1u << (axis * 2 + (dir > 0)));
        }
        std::array<std::uint16_t, MAX_GAMEPAD_ID> held{}, previous{};
    };

    struct ActionCheckResult {
        DeviceMedium medium = DeviceMedium::None;
        float value = 0.f;
        KeyCode matched_key = 0;
        uint8_t matched_modifiers = 0;
        bool matched_explicit = false;
        BindingActivity activity;
    };

    template <typename KeyCheckFn, typename ButtonCheckFn, typename AxisCheckFn,
              typename ModCheckFn>
    static ActionCheckResult check_single_action_impl(
        const GamepadID id, const ValidInputs &valid_inputs,
        KeyCheckFn key_check, ButtonCheckFn button_check, AxisCheckFn axis_check,
        ModCheckFn mod_check) {
        ActionCheckResult result;
        uint8_t current_mods = modifiers_from(mod_check);
        for (const auto &inp : valid_inputs) {
            DeviceMedium temp_medium = DeviceMedium::None;
            float temp = 0.f;
            KeyCode key = 0;
            uint8_t mods = 0;
            bool explicit_mods = false;
            if (inp.index() == 0) {
                const auto &chord = std::get<0>(inp);
                temp_medium = DeviceMedium::Keyboard;
                key = chord.key;
                mods = chord.required_modifiers;
                explicit_mods = chord.has_explicit_modifiers;
                if (key_check(chord.key)) {
                    if (chord.has_explicit_modifiers) {
                        if ((current_mods & chord.required_modifiers) == chord.required_modifiers)
                            temp = 1.f;
                    } else {
                        temp = 1.f;
                    }
                }
            } else if (inp.index() == 1) {
                temp_medium = DeviceMedium::GamepadAxis;
                temp = axis_check(id, std::get<1>(inp));
            } else if (inp.index() == 2) {
                temp_medium = DeviceMedium::GamepadButton;
                temp = button_check(id, std::get<2>(inp));
            } else if (inp.index() == 3) {
                temp_medium = DeviceMedium::MouseAxis;
                temp = visit_mouse_axis(std::get<3>(inp));
            }
            if (!std::isfinite(temp) || temp <= 0) continue;
            if (temp_medium == DeviceMedium::Keyboard) result.activity.keyboard = true;
            if (temp_medium == DeviceMedium::GamepadButton) result.activity.gamepad_button = true;
            if (temp_medium == DeviceMedium::GamepadAxis) {
                const int axis = static_cast<int>(std::get<1>(inp).axis);
                if (axis >= 0 && axis < 6)
                    result.activity.gamepad_axes |= static_cast<std::uint8_t>(1u << axis);
            }
            if (temp > result.value) {
                result.value = temp;
                result.medium = temp_medium;
                result.matched_key = key;
                result.matched_modifiers = mods;
                result.matched_explicit = explicit_mods;
            }
        }
        return result;
    }

    template <typename KeyCheckFn, typename ButtonCheckFn, typename AxisCheckFn>
    static ActionCheckResult check_single_action_impl(
        const GamepadID id, const ValidInputs &valid_inputs,
        KeyCheckFn key_check, ButtonCheckFn button_check, AxisCheckFn axis_check) {
        return check_single_action_impl(id, valid_inputs, key_check,
                                        button_check, axis_check, key_check);
    }

    static ActionCheckResult check_single_action_down(
        const GamepadID id, const ValidInputs &vis, const AxisEdges &) {
        return check_single_action_impl(id, vis, is_key_down,
            [](GamepadID gid, auto btn) { return visit_button_down(gid, btn); },
            visit_axis, is_key_down);
    }
    static ActionCheckResult check_single_action_pressed(
        const GamepadID id, const ValidInputs &vis, const AxisEdges &edges) {
        return check_single_action_impl(id, vis, is_key_pressed,
            [](GamepadID gid, auto btn) { return is_gamepad_button_pressed(gid, btn) ? 1.f : 0.f; },
            [&](GamepadID gid, GamepadAxisWithDir a) { return edges.pressed(gid, a) ? visit_axis(gid, a) : 0.f; },
            is_key_down);
    }
    static ActionCheckResult check_single_action_pressed_repeat(
        const GamepadID id, const ValidInputs &vis, const AxisEdges &edges) {
        return check_single_action_impl(id, vis, is_key_pressed_repeat,
            [](GamepadID gid, auto btn) { return is_gamepad_button_pressed(gid, btn) ? 1.f : 0.f; },
            [&](GamepadID gid, GamepadAxisWithDir a) { return edges.pressed(gid, a) ? visit_axis(gid, a) : 0.f; },
            is_key_down);
    }

    // Keys and mouse axes belong to the machine, gamepad bindings to a
    // pad. The collecting systems poll the shared half once and the
    // gamepad half per pad: polling everything per pad gave a keyboard
    // entry one copy per pad, and whichever binding tied for strongest
    // took the entry's medium, so a pad button pressed in the same frame
    // as its action's key simply vanished from the collector. Per-player
    // accessors can't recover information the collector already threw
    // away, so the split lives here rather than in them.
    struct SplitBindings {
        ValidInputs shared;
        ValidInputs gamepad;
    };
    static SplitBindings split_bindings(const ValidInputs &vis) {
        SplitBindings out;
        for (const auto &binding : vis)
            (binding.index() == 1 || binding.index() == 2 ? out.gamepad
                                                           : out.shared)
                .push_back(binding);
        return out;
    }

    // When an exclusive chord matches a key, suppress permissive (bare-key)
    // actions that matched the same physical key. E.g., if Shift+LEFT fires
    // TextSelectLeft (exclusive), don't also fire WidgetLeft (permissive LEFT).
    static void suppress_permissive_duplicates(std::vector<ActionDone> &actions) {
        // Collect keys claimed by exclusive chord matches
        std::vector<std::pair<KeyCode, uint8_t>> claimed;
        for (const auto &ad : actions) {
            if (ad.medium == DeviceMedium::Keyboard &&
                ad.has_explicit_modifiers && ad.matched_key != 0) {
                claimed.emplace_back(ad.matched_key, ad.required_modifiers);
            }
        }
        if (claimed.empty()) return;

        std::erase_if(actions, [&](const ActionDone &ad) {
            if (ad.medium != DeviceMedium::Keyboard) return false;
            for (const auto &[key, mods] : claimed) {
                if (ad.matched_key != key) continue;
                if (!ad.has_explicit_modifiers) return true;
                if (mods != ad.required_modifiers &&
                    (mods & ad.required_modifiers) == ad.required_modifiers)
                    return true;
            }
            return false;
        });
    }

    struct Repeat {
        float delay = 0.25f;
        float rate = 0.05f;
        float until_next = -1.f;

        int tick(bool held, float dt) {
            VALIDATE(rate > 0.f, "input::Repeat needs a positive rate");
            if (!held) {
                until_next = -1.f;
                return 0;
            }
            if (until_next < 0.f) {
                until_next = delay;
                return 1;
            }
            until_next -= dt;
            int fires = 0;
            while (until_next <= 0.f) {
                until_next += rate;
                ++fires;
            }
            return fires;
        }
    };

    struct MultiClick {
        float max_interval = 0.4f;
        float slop = 6.f;
        int max_clicks = 3;
        int streak = 0;
        float last_time = -1.f;
        Vector2Type last_pos{};

        int update(const bool pressed, const Vector2Type pos,
                   const float now) {
            if (!pressed) return 0;

            const bool within =
                streak > 0 && (now - last_time) <= max_interval &&
                distance_sq(pos, last_pos) <= slop * slop;
            streak = within ? (streak >= max_clicks ? 1 : streak + 1) : 1;
            last_time = now;
            last_pos = pos;
            return streak;
        }

        void reset() {
            streak = 0;
            last_time = -1.f;
            last_pos = {};
        }

        int count() const { return streak; }
    };

    struct InputActivity {
        bool any = false;
        bool pressed = false;
        std::uint64_t frame = 0;
        std::uint64_t last_activity_frame = 0;
    };

    struct InputCollector : public BaseComponent {
        DeviceActivity device_activity;
        InputActivity activity;
        AxisEdges axis_edges;
        std::vector<input::ActionDone> inputs;
        std::vector<input::ActionDone> inputs_pressed;
        std::vector<input::ActionDone> inputs_pressed_repeat;
        // Held actions the layered system cut during this collection,
        // because an input overlay opened, closed, or changed, a gamepad
        // disconnected, or the window lost focus. Each entry carries the
        // amounts the action had in the last frame it was held, and the
        // list lasts one frame. It exists because a cut action otherwise
        // looks exactly like the player letting go, so a stroke ended by
        // closing a drawing overlay would commit a mark. Mouse motion is
        // never in here, since a delta isn't held. The non-layered system
        // clears the list and leaves it empty.
        std::vector<input::ActionDone> inputs_cancelled;
        float since_last_input = 0.f;
        // The blunt gate behind input::set_actions_enabled. It lives on
        // the collector rather than in a global so two worlds collecting
        // through their own collectors don't switch each other off.
        bool actions_enabled = true;

        void note_activity_frame() {
            ++activity.frame;
            activity.pressed = !inputs_pressed.empty() ||
                               !inputs_pressed_repeat.empty();
            activity.any = activity.pressed || !inputs.empty();
            if (activity.any) activity.last_activity_frame = activity.frame;
        }
    };

    using InputCollectorInputAction = InputCollector;

    static std::vector<int> actions_using(
        const std::map<int, ValidInputs> &mapping, const AnyInput &binding) {
        std::vector<int> actions;
        for (const auto &[action, inputs] : mapping)
            if (std::ranges::find(inputs, binding) != inputs.end())
                actions.push_back(action);
        return actions;
    }

    struct ProvidesMaxGamepadID : public BaseComponent {
        int max_gamepad_available = 0;
        size_t count() const { return (size_t) max_gamepad_available + 1; }
    };

    struct ProvidesInputMapping : public BaseComponent {
        using GameMapping = std::map<int, input::ValidInputs>;
        GameMapping mapping;
        ProvidesInputMapping(const GameMapping start_mapping)
            : mapping(start_mapping) {}

        void set_binding(int action, const input::ValidInputs &inputs) {
            mapping[action] = inputs;
        }
        void clear_binding(int action) { mapping.erase(action); }
        std::vector<int> actions_using(const input::AnyInput &binding) const {
            return input::actions_using(mapping, binding);
        }
    };

    struct RenderConnectedGamepads : System<input::ProvidesMaxGamepadID> {
        virtual void for_each_with(
            const Entity &, const input::ProvidesMaxGamepadID &mxGamepadID,
            const float) const override {
            draw_text(("Gamepads connected: " +
                       std::to_string(mxGamepadID.max_gamepad_available)),
                      400, 60, 20);
        }
    };

    struct PossibleInputCollector {
        std::optional<std::reference_wrapper<InputCollector>> data;
        PossibleInputCollector(
            const std::optional<std::reference_wrapper<InputCollector>> d)
            : data(d) {}
        PossibleInputCollector(InputCollector &d) : data(d) {}
        PossibleInputCollector() : data({}) {}
        bool has_value() const { return data.has_value(); }
        bool valid() const { return has_value(); }

        [[nodiscard]] std::vector<input::ActionDone> &inputs() {
            return data.value().get().inputs;
        }

        [[nodiscard]] std::vector<input::ActionDone> &inputs_pressed() {
            return data.value().get().inputs_pressed;
        }

        [[nodiscard]] std::vector<input::ActionDone> &inputs_pressed_repeat() {
            return data.value().get().inputs_pressed_repeat;
        }

        [[nodiscard]] std::vector<input::ActionDone> &inputs_cancelled() {
            return data.value().get().inputs_cancelled;
        }

        [[nodiscard]] float since_last_input() {
            return data.value().get().since_last_input;
        }

        [[nodiscard]] InputActivity input_activity() const {
            return data.value().get().activity;
        }
    };

    static auto get_input_collector() -> PossibleInputCollector {
        if (!EntityHelper::has_singleton<InputCollector>()) return {};
        InputCollector *ic = EntityHelper::get_singleton_cmp<InputCollector>();
        if (ic == nullptr) return {};
        return *ic;
    }

    static InputActivity input_activity() {
        auto collector = get_input_collector();
        if (!collector.has_value()) return {};
        return collector.input_activity();
    }

    template <typename Action>
        requires std::is_enum_v<Action>
    static bool is_held(Action action) {
        auto collector = get_input_collector();
        return collector.has_value() &&
               std::ranges::any_of(collector.inputs(), [&](const ActionDone &done) {
                   return done.action == static_cast<int>(action);
               });
    }

    template <typename Action>
        requires std::is_enum_v<Action>
    static bool is_pressed(Action action) {
        auto collector = get_input_collector();
        return collector.has_value() &&
               std::ranges::any_of(collector.inputs_pressed(), [&](const ActionDone &done) {
                   return done.action == static_cast<int>(action);
               });
    }

    // True for the one frame in which the layered system cut a held
    // action. Check it before treating a missing held action as released.
    template <typename Action>
        requires std::is_enum_v<Action>
    static bool is_cancelled(Action action) {
        auto collector = get_input_collector();
        return collector.has_value() &&
               std::ranges::any_of(collector.inputs_cancelled(), [&](const ActionDone &done) {
                   return done.action == static_cast<int>(action);
               });
    }

    // How far an action is held this frame: the strongest amount among
    // the bindings that collected, or 0 when none did. This is the held
    // list, not the pressed one, so a key tapped and released between
    // collections reports 0 here while is_pressed still sees its edge,
    // and an axis reports the collector's own per-axis amount (0 inside
    // ProvidesInputConfig::gamepad_deadzone, the raw magnitude outside
    // it). Games that need a vector below that deadzone want stick().
    template <typename Action>
        requires std::is_enum_v<Action>
    static float amount(Action action) {
        auto collector = get_input_collector();
        if (!collector.has_value()) return 0.f;
        float strongest = 0.f;
        for (const ActionDone &done : collector.inputs())
            if (done.action == static_cast<int>(action))
                strongest = std::max(strongest, done.amount_pressed);
        return strongest;
    }

    // Whether this frame's press edge came through one medium. A press
    // collected from several bindings keeps one entry per gamepad id the
    // system polled, with the strongest binding's medium on it, so this
    // answers "did the keyboard do it" for the common one-keyboard case
    // without the caller walking inputs_pressed() again.
    template <typename Action>
        requires std::is_enum_v<Action>
    static bool is_pressed(Action action, DeviceMedium medium) {
        auto collector = get_input_collector();
        return collector.has_value() &&
               std::ranges::any_of(collector.inputs_pressed(), [&](const ActionDone &done) {
                   return done.action == static_cast<int>(action) &&
                          done.medium == medium;
               });
    }

   private:
    // Per-player means gamepad entries only. The collector polls the
    // keyboard (and the mouse axes) once per gamepad id, so a keyboard
    // entry's id says which poll found it, not which player pressed it.
    // Counting those here would hand player two every key player one
    // touched, which is exactly the local-multiplayer bug these
    // accessors exist to prevent. Keyboard press edges belong to
    // is_pressed(action, DeviceMedium::Keyboard).
    static bool action_done_by(const ActionDone &done, int action,
                               GamepadID id) {
        return done.action == action && done.id == id &&
               (done.medium == DeviceMedium::GamepadButton ||
                done.medium == DeviceMedium::GamepadAxis);
    }

   public:
    template <typename Action>
        requires std::is_enum_v<Action>
    static bool is_held(Action action, GamepadID id) {
        auto collector = get_input_collector();
        return collector.has_value() &&
               std::ranges::any_of(collector.inputs(), [&](const ActionDone &done) {
                   return action_done_by(done, static_cast<int>(action), id);
               });
    }

    template <typename Action>
        requires std::is_enum_v<Action>
    static bool is_pressed(Action action, GamepadID id) {
        auto collector = get_input_collector();
        return collector.has_value() &&
               std::ranges::any_of(collector.inputs_pressed(), [&](const ActionDone &done) {
                   return action_done_by(done, static_cast<int>(action), id);
               });
    }

    // Suspend action collection without adopting the UI plugin or a
    // layered mapping: a debug console can take the keyboard while WASD
    // stops moving the game. Both collecting systems still clear their
    // lists and still sample axis and mouse-button edges while the gate
    // is shut, so nothing held through the suspension arrives as a fresh
    // press when it opens; held levels simply resume, because this is a
    // gate rather than an overlay's suppress-until-release. Direct reads
    // (is_key_pressed, get_char_pressed, stick) are not gated, which is
    // what lets the console itself read typing. A call made before the
    // collector exists has nowhere to land and does nothing.
    static void set_actions_enabled(bool enabled) {
        if (auto *collector = EntityHelper::get_singleton_cmp<InputCollector>())
            collector->actions_enabled = enabled;
    }

    static bool actions_enabled() {
        const auto *collector =
            EntityHelper::get_singleton_cmp<InputCollector>();
        return collector == nullptr || collector->actions_enabled;
    }

    enum struct StickSide { Left, Right };

    // A stick exactly as the backend (or the e2e injector, which
    // get_gamepad_axis_mvt already routes through) reports it: no
    // deadzone, no rescaling, no clamping. Flick and release detection
    // needs the travel below any gameplay deadzone, and a disconnected
    // pad is the zero vector rather than whatever its axes last said.
    static Vector2Type stick_raw(GamepadID id, StickSide side) {
        if (!is_gamepad_available(id)) return {0.f, 0.f};
        const int x_axis = side == StickSide::Left ? gamepad_axes::LEFT_X
                                                   : gamepad_axes::RIGHT_X;
        const int y_axis = side == StickSide::Left ? gamepad_axes::LEFT_Y
                                                   : gamepad_axes::RIGHT_Y;
        return {get_gamepad_axis_mvt(id, static_cast<GamepadAxis>(x_axis)),
                get_gamepad_axis_mvt(id, static_cast<GamepadAxis>(y_axis))};
    }

    // Radial deadzone: the vector's magnitude decides, never each axis
    // alone, so a diagonal push isn't eaten corner-first the way the
    // collector's per-axis check eats it. Outside the deadzone the
    // remaining travel rescales onto [0, 1] with the direction kept, and
    // a magnitude past 1 (a square-gated stick in a corner) clamps to 1
    // first, so a corner is full tilt rather than 41% more than full.
    // A deadzone at or past 1 leaves nothing usable and answers zero.
    static Vector2Type apply_radial_deadzone(Vector2Type v, float deadzone) {
        const float zone = std::max(0.f, deadzone);
        if (zone >= 1.f) return {0.f, 0.f};
        const float magnitude = std::sqrt(v.x * v.x + v.y * v.y);
        if (!std::isfinite(magnitude) || magnitude <= zone)
            return {0.f, 0.f};
        const float scaled =
            (std::min(magnitude, 1.f) - zone) / (1.f - zone);
        const float factor = scaled / magnitude;
        return {v.x * factor, v.y * factor};
    }

    static Vector2Type stick(GamepadID id, StickSide side, float deadzone) {
        return apply_radial_deadzone(stick_raw(id, side), deadzone);
    }

    // The stick under ProvidesInputConfig::gamepad_deadzone, read as a
    // radius here where the collector reads it per axis.
    static Vector2Type stick(GamepadID id, StickSide side) {
        float deadzone = DEADZONE;
        if (const auto *cfg = EntityHelper::get_singleton_cmp<ProvidesInputConfig>())
            deadzone = cfg->gamepad_deadzone;
        return stick(id, side, deadzone);
    }

    static bool is_gamepad_axis_pressed(GamepadID id, GamepadAxis axis, int dir) {
        const auto *ic = EntityHelper::get_singleton_cmp<InputCollector>();
        VALIDATE(ic != nullptr, "is_gamepad_axis_pressed needs the input plugin's InputCollector");
        return ic->axis_edges.pressed(id, {axis, dir});
    }

    // TODO i would like to move this out of input namespace
    // at some point
    struct InputSystem
        : System<InputCollector, ProvidesMaxGamepadID, ProvidesInputMapping> {
        int fetch_max_gampad_id() {
            // Pads are contiguous, so the first missing id ends the run.
            // Every pad present is the case the old loop reported as none.
            for (int i = 0; i < ::afterhours::input::MAX_GAMEPAD_ID; i++)
                if (!is_gamepad_available(i)) return i - 1;
            return ::afterhours::input::MAX_GAMEPAD_ID - 1;
        }

        virtual void for_each_with(Entity &, InputCollector &collector,
                                   ProvidesMaxGamepadID &mxGamepadID,
                                   ProvidesInputMapping &input_mapper,
                                   const float dt) override {
            update_mouse_button_edges();
            mxGamepadID.max_gamepad_available =
                std::max(0, fetch_max_gampad_id());
            collector.inputs.clear();
            collector.inputs_pressed.clear();
            collector.inputs_pressed_repeat.clear();
            collector.inputs_cancelled.clear();
            collector.device_activity.begin_frame();
            collector.axis_edges.update(mxGamepadID.max_gamepad_available);

            auto collect = [&](auto check_fn, std::vector<ActionDone> &dest,
                               int gid, int action, const ValidInputs &vis) {
                const auto r = check_fn(gid, vis, collector.axis_edges);
                if (&dest == &collector.inputs_pressed) collector.device_activity.observe(gid, r.activity);
                if (r.value > 0.f)
                    dest.push_back(ActionDone(r.medium, gid, action, r.value,
                                             dt, r.matched_key,
                                             r.matched_modifiers,
                                             r.matched_explicit));
            };

            for (const auto &kv : input_mapper.mapping) {
                if (!collector.actions_enabled) break;
                const int action = kv.first;
                const SplitBindings split = split_bindings(kv.second);
                auto collect_all = [&](int gid, const ValidInputs &vis) {
                    if (vis.empty()) return;
                    collect(check_single_action_down, collector.inputs, gid, action, vis);
                    collect(check_single_action_pressed, collector.inputs_pressed, gid, action, vis);
                    collect(check_single_action_pressed_repeat, collector.inputs_pressed_repeat, gid, action, vis);
                };
                collect_all(0, split.shared);
                for (int i = 0; i <= mxGamepadID.max_gamepad_available; i++)
                    collect_all(i, split.gamepad);
            }

            collector.device_activity.end_frame(
                collector.actions_enabled &&
                (is_mouse_button_down(0) || is_mouse_button_down(1)));
            suppress_permissive_duplicates(collector.inputs);
            suppress_permissive_duplicates(collector.inputs_pressed);
            suppress_permissive_duplicates(collector.inputs_pressed_repeat);

            collector.note_activity_frame();
            if (collector.inputs.empty()) {
                collector.since_last_input += dt;
            } else {
                collector.since_last_input = 0;
            }
        }
    };

    static void add_singleton_components(
        Entity &entity,
        const ProvidesInputMapping::GameMapping inital_mapping) {
        entity.addComponent<InputCollector>();
        entity.addComponent<input::ProvidesMaxGamepadID>();
        entity.addComponent<input::ProvidesInputMapping>(inital_mapping);
        entity.addComponent<input::ProvidesInputConfig>();

        EntityHelper::registerSingleton<InputCollector>(entity);
        EntityHelper::registerSingleton<input::ProvidesMaxGamepadID>(entity);
        EntityHelper::registerSingleton<input::ProvidesInputMapping>(entity);
        EntityHelper::registerSingleton<input::ProvidesInputConfig>(entity);

        input::try_load_gamepad_mappings();
    }

    static void enforce_singletons(SystemManager &sm) {
        sm.register_update_system(
            std::make_unique<developer::EnforceSingleton<InputCollector>>());
        sm.register_update_system(
            std::make_unique<
                developer::EnforceSingleton<ProvidesMaxGamepadID>>());
        sm.register_update_system(
            std::make_unique<
                developer::EnforceSingleton<ProvidesInputMapping>>());
        sm.register_update_system(
            std::make_unique<
                developer::EnforceSingleton<ProvidesInputConfig>>());
    }

    // Default overload for PluginCore concept compatibility
    template <typename Action>
        requires std::is_enum_v<Action>
    static void add_singleton_components(
        Entity &entity, const std::map<Action, ValidInputs> &mapping) {
        ProvidesInputMapping::GameMapping by_int;
        for (const auto &[action, inputs] : mapping)
            by_int[static_cast<int>(action)] = inputs;
        add_singleton_components(entity, by_int);
    }
    static void add_singleton_components(Entity &entity) {
        // Note: This creates an empty input mapping. For actual usage, use the
        // overload that takes a GameMapping parameter.
        entity.addComponent<InputCollector>();
        entity.addComponent<input::ProvidesMaxGamepadID>();
        entity.addComponent<input::ProvidesInputMapping>(
            ProvidesInputMapping::GameMapping{});

        EntityHelper::registerSingleton<InputCollector>(entity);
        EntityHelper::registerSingleton<input::ProvidesMaxGamepadID>(entity);
        EntityHelper::registerSingleton<input::ProvidesInputMapping>(entity);

        input::try_load_gamepad_mappings();
    }

    static void register_update_systems(SystemManager &sm) {
        sm.register_update_system(
            std::make_unique<afterhours::input::InputSystem>());
    }

    // Renderer Systems:
    // RenderConnectedGamepads
};

// Compile-time verification that input satisfies the PluginCore concept
static_assert(developer::PluginCore<input>,
              "input must implement the core plugin interface");

struct InputPlugin {
    input::ProvidesInputMapping::GameMapping mapping{};

    template <typename Action>
        requires std::is_enum_v<Action>
    static InputPlugin from_enum(const std::map<Action, input::ValidInputs> &enum_mapping) {
        InputPlugin plugin;
        for (const auto &[action, inputs] : enum_mapping)
            plugin.mapping[static_cast<int>(action)] = inputs;
        return plugin;
    }

    void install(PluginContext &ctx) const {
        ctx.ensure_singleton<input::InputCollector>();
        ctx.ensure_singleton<input::ProvidesMaxGamepadID>();
        ctx.ensure_singleton<input::ProvidesInputMapping>(mapping);
        ctx.ensure_singleton<input::ProvidesInputConfig>();
        input::try_load_gamepad_mappings();
        ctx.add_system(Stage::PreUpdate,
                       std::make_unique<input::InputSystem>());
    }
};
static_assert(InstallablePlugin<InputPlugin>);

namespace layered_input_detail {

using LayerMapping = std::map<int, input::ValidInputs>;

// The physical control a binding names, without direction or modifiers.
// An overlay borrows controls at this grain, because a cursor that binds
// one direction of a stick shouldn't leave the opposite direction
// turning the camera, and a bare key shouldn't leave its chorded version
// firing underneath.
struct Control {
    enum class Kind { Key, GamepadButton, GamepadAxis, MouseAxis };
    Kind kind;
    int code;
    bool operator==(const Control &) const = default;
    auto operator<=>(const Control &) const = default;
    bool gamepad() const {
        return kind == Kind::GamepadButton || kind == Kind::GamepadAxis;
    }
};

// A control on a particular pad. Keys and mouse axes use -1, since the
// collector's per-pad loop would otherwise treat one keyboard as several.
struct ControlInstance {
    Control control;
    int gamepad_id;
    bool operator==(const ControlInstance &) const = default;
};

inline ControlInstance instance_of(Control control, int gamepad_id) {
    return {control, control.gamepad() ? gamepad_id : -1};
}

template <typename T>
bool contains(const std::vector<T> &values, const T &value) {
    return std::ranges::find(values, value) != values.end();
}

template <typename T>
void add_unique(std::vector<T> &values, const T &value) {
    if (!contains(values, value)) values.push_back(value);
}

// Raylib's button is an enum, while the other backends wrap an int so the
// variant doesn't have two int alternatives. These are templates because
// a discarded if-constexpr branch still has to be valid outside one.
template <typename Button = input::GamepadButton>
int button_code(Button button) {
    if constexpr (std::is_enum_v<Button>)
        return static_cast<int>(button);
    else
        return button.value;
}

template <typename Button = input::GamepadButton>
Button button_from_code(int code) {
    if constexpr (std::is_enum_v<Button>)
        return static_cast<Button>(code);
    else
        return Button(code);
}

inline Control control_of(const input::AnyInput &binding) {
    if (binding.index() == 0)
        return {Control::Kind::Key, std::get<0>(binding).key};
    if (binding.index() == 1)
        return {Control::Kind::GamepadAxis,
                static_cast<int>(std::get<1>(binding).axis)};
    if (binding.index() == 2)
        return {Control::Kind::GamepadButton, button_code(std::get<2>(binding))};
    return {Control::Kind::MouseAxis,
            static_cast<int>(std::get<3>(binding).axis)};
}

inline std::vector<Control> controls_in(const LayerMapping &mapping) {
    std::vector<Control> controls;
    for (const auto &[action, bindings] : mapping) {
        (void)action;
        for (const auto &binding : bindings) add_unique(controls, control_of(binding));
    }
    std::ranges::sort(controls);
    return controls;
}

// The overlay's actions plus whatever the active layer still owns.
// Consumption removes individual bindings rather than whole actions, so
// an alternate binding the overlay didn't borrow keeps working, and an
// action present in both layers merges into one entry instead of
// collecting twice.
inline LayerMapping merge_overlay(const LayerMapping *active,
                                  const LayerMapping *overlay,
                                  const std::vector<Control> &borrowed) {
    if (!overlay) return active ? *active : LayerMapping{};
    LayerMapping effective = *overlay;
    if (!active) return effective;
    for (const auto &[action, bindings] : *active) {
        for (const auto &binding : bindings) {
            if (contains(borrowed, control_of(binding))) continue;
            add_unique(effective[action], binding);
        }
    }
    return effective;
}

// Whether a level control is physically held right now. This only reads
// down states and axis positions, never press edges, because an E2E
// script's queued key press is consumed by reading it and the collector
// must be the one to see it. Mouse motion has no held level.
inline bool control_active(Control control, int gamepad_id) {
    switch (control.kind) {
        case Control::Kind::Key:
            return input::peek_key_down(control.code);
        case Control::Kind::GamepadButton:
            return input::is_gamepad_button_down(
                gamepad_id, button_from_code(control.code));
        case Control::Kind::GamepadAxis: {
            const auto axis = static_cast<input::GamepadAxis>(control.code);
            return input::visit_axis(gamepad_id, {axis, 1}) > 0.f ||
                   input::visit_axis(gamepad_id, {axis, -1}) > 0.f;
        }
        case Control::Kind::MouseAxis:
            return false;
    }
    return false;
}

// Whether this binding is contributing to a held action, modifiers
// included. It mirrors check_single_action_down for one binding.
inline bool binding_held(const input::AnyInput &binding, int gamepad_id,
                         uint8_t modifiers) {
    if (binding.index() == 0) {
        const auto &chord = std::get<0>(binding);
        return input::peek_key_down(chord.key) &&
               (!chord.has_explicit_modifiers ||
                (modifiers & chord.required_modifiers) == chord.required_modifiers);
    }
    if (binding.index() == 1)
        return input::visit_axis(gamepad_id, std::get<1>(binding)) > 0.f;
    if (binding.index() == 2)
        return input::is_gamepad_button_down(gamepad_id, std::get<2>(binding));
    return false;
}

struct HeldAction {
    input::ActionDone done;
    std::vector<Control> controls;
};

// What the last collection saw, plus the controls still suppressed from
// an earlier transition. A suppressed control stays out of the mapping
// until the player lets go of it, which is what stops a button held
// through an overlay close from landing on the layer underneath.
struct CollectState {
    std::vector<HeldAction> held_actions;
    std::vector<ControlInstance> held_controls;
    std::vector<ControlInstance> suppressed;
    std::vector<Control> borrowed;
    LayerMapping overlay_mapping;
    std::array<bool, input::MAX_GAMEPAD_ID> pads_available{};
    bool seen_focused = false;
    bool unfocused = false;
};

inline void prune_suppressed(CollectState &state, int max_gamepad) {
    std::erase_if(state.suppressed, [&](const ControlInstance &instance) {
        // A disconnected pad reads as released, so its controls stay
        // suppressed until it comes back and can be seen letting go.
        if (instance.control.gamepad() && instance.gamepad_id > max_gamepad)
            return false;
        return !control_active(instance.control, instance.gamepad_id);
    });
}

inline std::vector<ControlInstance> sample_held_controls(
    const std::vector<Control> &controls, int max_gamepad) {
    std::vector<ControlInstance> held;
    for (const Control control : controls) {
        if (control.kind == Control::Kind::MouseAxis) continue;
        if (!control.gamepad()) {
            if (control_active(control, -1)) held.push_back({control, -1});
            continue;
        }
        for (int gamepad_id = 0; gamepad_id <= max_gamepad; ++gamepad_id)
            if (control_active(control, gamepad_id))
                held.push_back({control, gamepad_id});
    }
    return held;
}

// Whether a control that was holding this action still feeds it. An
// action with an unborrowed alternate still held isn't cancelled.
inline bool still_fed(const HeldAction &held, const LayerMapping &effective,
                      const std::vector<ControlInstance> &suppressed) {
    const auto action = effective.find(held.done.action);
    if (action == effective.end()) return false;
    for (const Control control : held.controls) {
        if (contains(suppressed, instance_of(control, held.done.id))) continue;
        for (const auto &binding : action->second)
            if (control_of(binding) == control) return true;
    }
    return false;
}

template <typename Affected>
void cancel_affected(const CollectState &state, const LayerMapping &effective,
                     std::vector<input::ActionDone> &cancelled,
                     Affected affected) {
    for (const auto &held : state.held_actions) {
        const bool touched = std::ranges::any_of(
            held.controls,
            [&](Control control) { return affected(held, control); });
        if (!touched || still_fed(held, effective, state.suppressed)) continue;
        const bool already = std::ranges::any_of(
            cancelled, [&](const input::ActionDone &done) {
                return done.action == held.done.action && done.id == held.done.id;
            });
        if (!already) cancelled.push_back(held.done);
    }
}

}  // namespace layered_input_detail

template<typename LayerEnum>
struct LayeredInputSystem;

// Templated on project's layer enum (e.g., menu::State)
template<typename LayerEnum>
struct ProvidesLayeredInputMapping : public BaseComponent {
    using LayerMapping =
        std::map<int, input::ValidInputs>;  // action_id -> bindings

    std::map<LayerEnum, LayerMapping> layers;
    LayerEnum active_layer{};

    ProvidesLayeredInputMapping() = default;

    ProvidesLayeredInputMapping(
        const std::map<LayerEnum, LayerMapping> &initial_layers,
        LayerEnum starting_layer)
        : layers(initial_layers), active_layer(starting_layer) {}

    // Get bindings for an action in the active layer
    const input::ValidInputs &get_bindings(int action) const {
        static const input::ValidInputs empty{};
        auto layer_it = layers.find(active_layer);
        if (layer_it == layers.end()) return empty;
        auto action_it = layer_it->second.find(action);
        if (action_it == layer_it->second.end()) return empty;
        return action_it->second;
    }

    void set_active_layer(LayerEnum layer) { active_layer = layer; }
    LayerEnum get_active_layer() const { return active_layer; }

    // Modify a binding at runtime (for settings/remapping)
    void set_binding(LayerEnum layer, int action,
                     const input::ValidInputs &inputs) {
        layers[layer][action] = inputs;
    }

    void clear_binding(LayerEnum layer, int action) {
        auto layer_it = layers.find(layer);
        if (layer_it != layers.end()) {
            layer_it->second.erase(action);
        }
    }

    std::vector<int> actions_using(LayerEnum layer,
                                   const input::AnyInput &binding) const {
        auto layer_it = layers.find(layer);
        if (layer_it == layers.end()) return {};
        return input::actions_using(layer_it->second, binding);
    }

    // Let a temporary mode borrow the controls one layer binds, while the
    // active layer keeps everything else. A held drawing mode can take
    // the right stick and the interact button, for example, and walking
    // on the left stick carries on underneath it. Borrowing is by
    // physical control rather than by binding, so taking one direction of
    // a stick or a bare key also keeps the opposite direction and the
    // chorded version from firing underneath. An alternate binding the
    // overlay didn't borrow still works, and an action that exists in
    // both layers merges into one entry.
    //
    // There's one overlay at a time, and opening another replaces the
    // first. Opening returns false when the layer has no mapping. Like
    // set_active_layer, a change takes effect at the next collection.
    //
    // Controls held across a change don't change hands. The system
    // reports the held actions it cut in InputCollector::inputs_cancelled
    // for one frame, and it suppresses those controls until the player
    // lets go, so closing a drawing mode mid-stroke neither commits a
    // mark nor lands an interaction underneath. A gamepad disconnect and
    // a window focus loss cancel held input the same way, and neither one
    // closes the overlay. Mouse motion is the exception throughout,
    // because each frame's delta is new input rather than a held level.
    bool open_overlay(LayerEnum layer) {
        if (!layers.contains(layer)) return false;
        overlay_ = layer;
        return true;
    }

    void close_overlay() { overlay_.reset(); }
    bool is_overlay_open() const { return overlay_.has_value(); }
    std::optional<LayerEnum> get_overlay_layer() const { return overlay_; }

    // The bindings an action collects from right now, with the overlay's
    // borrowed controls already removed from the active layer. Prompts
    // read this, while get_bindings still means the active layer alone.
    // A control suppressed until the player lets go is still listed,
    // because it's borrowed rather than unbound.
    input::ValidInputs effective_bindings(int action) const {
        const LayerMapping effective = effective_mapping();
        const auto action_it = effective.find(action);
        return action_it == effective.end() ? input::ValidInputs{}
                                            : action_it->second;
    }

   private:
    friend struct LayeredInputSystem<LayerEnum>;

    const LayerMapping *find_layer(LayerEnum layer) const {
        const auto layer_it = layers.find(layer);
        return layer_it == layers.end() ? nullptr : &layer_it->second;
    }

    LayerMapping effective_mapping() const {
        const LayerMapping *overlay =
            overlay_ ? find_layer(*overlay_) : nullptr;
        return layered_input_detail::merge_overlay(
            find_layer(active_layer), overlay,
            overlay ? layered_input_detail::controls_in(*overlay)
                    : std::vector<layered_input_detail::Control>{});
    }

    std::optional<LayerEnum> overlay_;
    // The overlay the last collection used, so a change made between
    // frames is handled once, against what was actually held.
    std::optional<LayerEnum> collected_overlay_;
    layered_input_detail::CollectState collect_state_;
};

template<typename LayerEnum>
struct LayeredInputSystem
    : System<input::InputCollector, input::ProvidesMaxGamepadID,
             ProvidesLayeredInputMapping<LayerEnum>> {
    int fetch_max_gamepad_id() {
        for (int i = 0; i < input::MAX_GAMEPAD_ID; i++)
            if (!input::is_gamepad_available(i)) return i - 1;
        return input::MAX_GAMEPAD_ID - 1;
    }

    virtual void for_each_with(Entity &, input::InputCollector &collector,
                               input::ProvidesMaxGamepadID &maxGamepad,
                               ProvidesLayeredInputMapping<LayerEnum> &mapper,
                               float dt) override {
        using namespace layered_input_detail;
        input::update_mouse_button_edges();
        // The raw maximum says which pads exist; the clamped one keeps the
        // keyboard polling on pad 0 when none do, as it always has. Pads
        // are contiguous here, because fetch stops at the first missing id.
        const int max_available = fetch_max_gamepad_id();
        maxGamepad.max_gamepad_available = std::max(0, max_available);
        collector.inputs.clear();
        collector.inputs_pressed.clear();
        collector.inputs_pressed_repeat.clear();
        collector.inputs_cancelled.clear();
        collector.device_activity.begin_frame();
        collector.axis_edges.update(maxGamepad.max_gamepad_available);

        auto &state = mapper.collect_state_;
        // A layer erased after it was opened as an overlay counts as
        // closing it, so its held actions are cancelled rather than lost.
        if (mapper.overlay_ && !mapper.find_layer(*mapper.overlay_))
            mapper.overlay_.reset();
        const LayerMapping *active = mapper.find_layer(mapper.active_layer);
        const LayerMapping *overlay =
            mapper.overlay_ ? mapper.find_layer(*mapper.overlay_) : nullptr;
        const LayerMapping overlay_mapping = overlay ? *overlay : LayerMapping{};
        const std::vector<Control> borrowed = controls_in(overlay_mapping);
        LayerMapping merged;
        if (overlay) merged = merge_overlay(active, overlay, borrowed);
        const LayerMapping &effective =
            overlay ? merged : (active ? *active : merged);

        std::vector<Control> all_controls;
        for (const auto &[layer, mapping] : mapper.layers) {
            (void)layer;
            for (const Control control : controls_in(mapping))
                add_unique(all_controls, control);
        }

        std::vector<int> disconnected;
        for (int i = 0; i < input::MAX_GAMEPAD_ID; ++i) {
            const bool available = i <= max_available;
            if (state.pads_available[i] && !available) disconnected.push_back(i);
            state.pads_available[i] = available;
        }

        // Only a window that has reported focus can lose it. Headless and
        // E2E runs never do, so they keep polling exactly as before.
        bool focus_lost = false, refocused = false;
        if (input::is_window_focused()) {
            refocused = state.unfocused;
            state.unfocused = false;
            state.seen_focused = true;
        } else if (state.seen_focused && !state.unfocused) {
            state.unfocused = true;
            focus_lost = true;
        }

        const bool overlay_changed =
            mapper.overlay_ != mapper.collected_overlay_ ||
            overlay_mapping != state.overlay_mapping;
        std::vector<Control> involved = state.borrowed;
        for (const Control control : borrowed) add_unique(involved, control);

        if (focus_lost) {
            for (const auto &held : state.held_actions)
                if (!held.controls.empty())
                    collector.inputs_cancelled.push_back(held.done);
        } else if (!state.unfocused) {
            // Suppress first and prune what the player has already let go
            // of, so a natural release between frames isn't reported as a
            // cancellation and doesn't leave a control latched.
            if (overlay_changed)
                for (const auto &instance : state.held_controls)
                    if (contains(involved, instance.control))
                        add_unique(state.suppressed, instance);
            for (const auto &instance : state.held_controls)
                if (instance.control.gamepad() &&
                    contains(disconnected, instance.gamepad_id))
                    add_unique(state.suppressed, instance);
            if (refocused)
                // Anything still held may be a key the backend never saw
                // released, so it needs a fresh press either way.
                for (const auto &instance :
                     sample_held_controls(all_controls, max_available))
                    add_unique(state.suppressed, instance);
            prune_suppressed(state, max_available);

            if (overlay_changed)
                cancel_affected(
                    state, effective, collector.inputs_cancelled,
                    [&](const HeldAction &held, Control control) {
                        return contains(involved, control) &&
                               control_active(control, held.done.id);
                    });
            if (!disconnected.empty())
                cancel_affected(
                    state, effective, collector.inputs_cancelled,
                    [&](const HeldAction &held, Control control) {
                        return control.gamepad() &&
                               contains(disconnected, held.done.id);
                    });
        }

        auto collect = [&](auto check_fn, std::vector<input::ActionDone> &dest,
                           int gid, int action, const input::ValidInputs &vis) {
            const auto r = check_fn(gid, vis, collector.axis_edges);
            if (&dest == &collector.inputs_pressed) collector.device_activity.observe(gid, r.activity);
            if (r.value > 0.f)
                dest.push_back(input::ActionDone(r.medium, gid, action, r.value,
                                                 dt, r.matched_key,
                                                 r.matched_modifiers,
                                                 r.matched_explicit));
            return r.value > 0.f;
        };

        std::map<std::pair<int, int>, std::vector<Control>> held_by_action;
        if (!state.unfocused && collector.actions_enabled) {
            const uint8_t modifiers = input::get_current_modifiers();
            for (const auto &[action, valid_inputs] : effective) {
                const auto split = input::split_bindings(valid_inputs);
                auto collect_one = [&](int gamepad_id,
                                       const input::ValidInputs &bindings) {
                    input::ValidInputs filtered;
                    const input::ValidInputs *vis = &bindings;
                    if (!state.suppressed.empty()) {
                        for (const auto &binding : bindings)
                            if (!contains(state.suppressed,
                                          instance_of(control_of(binding), gamepad_id)))
                                filtered.push_back(binding);
                        if (filtered.empty()) return;
                        vis = &filtered;
                    }
                    if (vis->empty()) return;
                    if (collect(input::check_single_action_down, collector.inputs, gamepad_id, action, *vis))
                        for (const auto &binding : *vis)
                            if (binding_held(binding, gamepad_id, modifiers))
                                add_unique(held_by_action[{action, gamepad_id}],
                                           control_of(binding));
                    collect(input::check_single_action_pressed, collector.inputs_pressed, gamepad_id, action, *vis);
                    collect(input::check_single_action_pressed_repeat, collector.inputs_pressed_repeat, gamepad_id, action, *vis);
                };
                collect_one(0, split.shared);
                for (int gamepad_id = 0;
                     gamepad_id <= maxGamepad.max_gamepad_available; gamepad_id++)
                    collect_one(gamepad_id, split.gamepad);
            }
        }

        collector.device_activity.end_frame(
            !state.unfocused && collector.actions_enabled &&
            (input::is_mouse_button_down(0) || input::is_mouse_button_down(1)));
        input::suppress_permissive_duplicates(collector.inputs);
        input::suppress_permissive_duplicates(collector.inputs_pressed);
        input::suppress_permissive_duplicates(collector.inputs_pressed_repeat);

        // Remember what this collection actually delivered, plus every
        // bound control that's physically held. The second part covers a
        // trigger only the overlay binds, held before the overlay opened.
        state.held_actions.clear();
        for (const auto &done : collector.inputs) {
            const auto controls = held_by_action.find({done.action, done.id});
            state.held_actions.push_back(
                {done, controls == held_by_action.end()
                           ? std::vector<Control>{}
                           : controls->second});
        }
        state.held_controls =
            state.unfocused
                ? std::vector<ControlInstance>{}
                : sample_held_controls(all_controls, max_available);
        state.borrowed = borrowed;
        state.overlay_mapping = overlay_mapping;
        mapper.collected_overlay_ = mapper.overlay_;

        collector.note_activity_frame();
        if (collector.inputs.empty()) {
            collector.since_last_input += dt;
        } else {
            collector.since_last_input = 0.f;
        }
    }
};

// Plugin registration helper for layered input
template<typename LayerEnum>
struct layered_input : developer::Plugin {
    static void add_singleton_components(
        Entity &entity,
        const std::map<LayerEnum, std::map<int, input::ValidInputs>> &mapping,
        LayerEnum starting_layer) {
        entity.addComponent<input::InputCollector>();
        entity.addComponent<input::ProvidesMaxGamepadID>();
        entity.addComponent<ProvidesLayeredInputMapping<LayerEnum>>(
            mapping, starting_layer);

        EntityHelper::registerSingleton<input::InputCollector>(entity);
        EntityHelper::registerSingleton<input::ProvidesMaxGamepadID>(entity);
        EntityHelper::registerSingleton<ProvidesLayeredInputMapping<LayerEnum>>(
            entity);

        input::try_load_gamepad_mappings();
    }

    // Default overload for PluginCore concept compatibility (empty mapping)
    static void add_singleton_components(Entity &entity) {
        add_singleton_components(
            entity, std::map<LayerEnum, std::map<int, input::ValidInputs>>{},
            LayerEnum{});
    }

    static void register_update_systems(SystemManager &sm) {
        sm.register_update_system(
            std::make_unique<LayeredInputSystem<LayerEnum>>());
    }

    static void enforce_singletons(SystemManager &sm) {
        sm.register_update_system(
            std::make_unique<
                developer::EnforceSingleton<input::InputCollector>>());
        sm.register_update_system(
            std::make_unique<
                developer::EnforceSingleton<input::ProvidesMaxGamepadID>>());
        // Note: Can't enforce ProvidesLayeredInputMapping without knowing
        // LayerEnum at compile time
    }
};

template <typename LayerEnum> struct LayeredInputPlugin {
    std::map<LayerEnum, std::map<int, input::ValidInputs>> mapping{};
    LayerEnum starting_layer{};

    void install(PluginContext &ctx) const {
        ctx.ensure_singleton<input::InputCollector>();
        ctx.ensure_singleton<input::ProvidesMaxGamepadID>();
        ctx.ensure_singleton<ProvidesLayeredInputMapping<LayerEnum>>(mapping,
                                                                     starting_layer);
        input::try_load_gamepad_mappings();
        ctx.add_system(Stage::PreUpdate,
                       std::make_unique<LayeredInputSystem<LayerEnum>>());
    }
};

}  // namespace afterhours

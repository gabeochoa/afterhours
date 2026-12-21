// E2E Testing Framework - Built-in Command Handlers
// Systems that process PendingE2ECommand entities
#pragma once

#include <algorithm>
#include <chrono>
#include <concepts>
#include <filesystem>
#include <atomic>
#include <format>
#include <functional>
#include <optional>
#include <sstream>
#include <tuple>
#include <utility>
#include <set>
#include <type_traits>

#include "../../font_helper.h"
#include "../../logging.h"
#include "../animation.h"
#include "../ui/components.h"
#include "../ui/ui_collection.h"
#include "../ui/ui_core_components.h"
#include "../window_manager.h"
#include "native_input.h"
#include "pending_command.h"
#include "test_input.h"
#include "visible_text.h"

namespace afterhours {
namespace testing {

// Fetch current screen dimensions for resolving %-based coordinates.
inline std::pair<float, float> e2e_screen_size() {
    auto *pcr = EntityHelper::get_singleton_cmp<
        window_manager::ProvidesCurrentResolution>();
    if (pcr)
        return {static_cast<float>(pcr->width()),
                static_cast<float>(pcr->height())};
    return {1280.f, 720.f};  // fallback
}

namespace resize_steps_detail {
inline int step = 0;
inline int start_w = 0, start_h = 0;

inline void reset() {
    step = 0;
    start_w = 0;
    start_h = 0;
}
}

inline bool render_checkpoint_pending(PendingE2ECommand &cmd) {
    if (cmd.seen_render < 0) return false;
    if (cmd.seen_render ==
        static_cast<long long>(VisibleTextRegistry::instance().generation())) {
        cmd.retry();
        return true;
    }
    return false;
}

// Handle 'type "text"' command - types characters
struct HandleTypeCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("type")) return;
        if (!cmd.has_args(1)) {
            cmd.fail("type requires text argument");
            return;
        }

        // Clear any leftover chars before pushing new ones
        test_input::clear_queue();
        if (!test_input::push_text(cmd.arg(0))) {
            cmd.fail("type text is not valid UTF-8");
            return;
        }
        cmd.consume();
    }
};

// Handle 'key COMBO' command - presses key combo
// Helper to track pending key releases across frames
namespace key_release_detail {
inline bool pending_ctrl = false;
inline bool pending_shift = false;
inline bool pending_alt = false;
inline bool pending_super = false;
inline int pending_key = 0;
inline int release_countdown = 0;

inline void reset() {
    pending_ctrl = false;
    pending_shift = false;
    pending_alt = false;
    pending_super = false;
    pending_key = 0;
    release_countdown = 0;
}
}  // namespace key_release_detail

// System to release keys after the app has processed them
// This runs every frame and counts down to release
struct HandleKeyReleaseSystem : System<> {
    bool should_iterate() const override { return false; }
    virtual void once(float) override {
        using namespace key_release_detail;
        if (release_countdown == 0) return;
        if (--release_countdown > 0) return;

        // Release all pending keys
        if (pending_ctrl) input_injector::set_key_up(keys::LEFT_CONTROL);
        if (pending_shift) input_injector::set_key_up(keys::LEFT_SHIFT);
        if (pending_alt) input_injector::set_key_up(keys::LEFT_ALT);
        if (pending_super) input_injector::set_key_up(keys::LEFT_SUPER);
        if (pending_key > 0) input_injector::set_key_up(pending_key);
        reset();
    }
};

struct HandleKeyCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("key")) return;
        if (cmd.args.empty()) {
            cmd.fail("key command requires argument");
            return;
        }

        using namespace key_release_detail;

        auto combo = parse_key_combo(cmd.args[0]);

        // Hold modifiers, do not press them. set_key_down emits a press, and
        // an app that maps a modifier to an action (LEFT_SHIFT -> WidgetMod)
        // then fires it alongside the real key; whichever lands last wins
        // last_action, so pressed(WidgetPress) silently misses. Same reason
        // shift_tab uses set_key_held.
        if (combo.ctrl) input_injector::set_key_held(keys::LEFT_CONTROL);
        if (combo.shift) input_injector::set_key_held(keys::LEFT_SHIFT);
        if (combo.alt) input_injector::set_key_held(keys::LEFT_ALT);
        if (combo.super) input_injector::set_key_held(keys::LEFT_SUPER);

        // Mark key as pressed via injector only. Do NOT also push_key to
        // the queue — the injector has a 1-frame delay which causes the queue
        // copy to fire one frame earlier, resulting in a double-press.
        input_injector::set_key_down(combo.key);

        // Schedule release in 2 frames (gives app time to process)
        pending_ctrl = combo.ctrl;
        pending_shift = combo.shift;
        pending_alt = combo.alt;
        pending_super = combo.super;
        pending_key = combo.key;
        release_countdown = 2;

        cmd.consume();
    }
};

// 'hold_key KEY' / 'release_key KEY': `key` only taps, so held movement
// needs these. The key stays down until released or the test state resets.
struct HandleHoldKeyCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() ||
            (!cmd.is("hold_key") && !cmd.is("release_key")))
            return;
        const int code = cmd.args.empty() ? 0 : key_from_name(cmd.args[0]);
        if (code == 0) {
            cmd.fail(cmd.name + ": unknown key '" +
                     (cmd.args.empty() ? "" : cmd.args[0]) + "'");
            return;
        }
        if (cmd.is("hold_key"))
            input_injector::set_key_down(code);
        else
            input_injector::set_key_up(code);
        cmd.consume();
    }
};

// Handle 'click x y' command - clicks at coordinates
// Coordinates support '%' suffix for screen-relative positioning.
struct HandleClickCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("click")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("click requires x y arguments");
            return;
        }

        auto [sw, sh] = e2e_screen_size();
        test_input::simulate_click(cmd.coord_arg(0, sw), cmd.coord_arg(1, sh));
        cmd.consume();
    }
};

// Handle 'right_click x y' command - secondary click at coordinates.
struct HandleRightClickCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("right_click")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("right_click requires x y arguments");
            return;
        }

        auto [sw, sh] = e2e_screen_size();
        test_input::simulate_right_click(cmd.coord_arg(0, sw),
                                         cmd.coord_arg(1, sh));
        cmd.consume();
    }
};

// Handle 'middle_click x y' command - tertiary click at coordinates.
struct HandleMiddleClickCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("middle_click")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("middle_click requires x y arguments");
            return;
        }

        auto [sw, sh] = e2e_screen_size();
        test_input::simulate_middle_click(cmd.coord_arg(0, sw),
                                          cmd.coord_arg(1, sh));
        cmd.consume();
    }
};

// Handle 'middle_down x y' / 'middle_up' - held tertiary press, for anything
// that drags with the middle button rather than tapping it.
struct HandleMiddleDownCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("middle_down")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("middle_down requires x y arguments");
            return;
        }

        auto [sw, sh] = e2e_screen_size();
        test_input::set_mouse_position(cmd.coord_arg(0, sw),
                                       cmd.coord_arg(1, sh));
        auto &m = input_injector::detail::mouse;
        m.middle_down = true;
        m.middle_just_pressed = true;
        m.middle_press_read = false;
        m.press_frames = 1;
        // Held until middle_up, so the same sticky-auto_release trap that
        // mouse_down documents applies here.
        m.auto_release = false;
        m.active = true;
        cmd.consume();
    }
};

struct HandleMiddleUpCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("middle_up")) return;
        auto &m = input_injector::detail::mouse;
        m.middle_down = false;
        m.press_frames = 0;
        m.auto_release = false;
        m.active = true;
        cmd.consume();
    }
};

struct HandleRightDownCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("right_down")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("right_down requires x y arguments");
            return;
        }

        auto [sw, sh] = e2e_screen_size();
        test_input::simulate_right_press(cmd.coord_arg(0, sw),
                                         cmd.coord_arg(1, sh));
        cmd.consume();
    }
};

struct HandleRightUpCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("right_up")) return;
        test_input::simulate_right_release();
        cmd.consume();
    }
};

// Handle 'double_click x y' command — two clicks with frame delay for
// multi-click detection. Uses a phase counter so the command stays pending
// across frames while the first click's auto-release completes.
namespace double_click_detail {
inline int phase = 0;
inline float stored_x = 0, stored_y = 0;

inline void reset() {
    phase = 0;
    stored_x = 0;
    stored_y = 0;
}
} // namespace double_click_detail

struct HandleDoubleClickCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("double_click")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("double_click requires x y arguments");
            return;
        }

        using namespace double_click_detail;
        auto [sw, sh] = e2e_screen_size();
        float x = cmd.coord_arg(0, sw);
        float y = cmd.coord_arg(1, sh);

        if (phase == 0) {
            // Phase 0: inject first click
            stored_x = x;
            stored_y = y;
            test_input::simulate_click(x, y);
            phase = 1;
            cmd.retry(); // Tell runner to retry next frame
        } else if (phase < 3) {
            // Phases 1-2: wait for first click's auto-release to complete
            phase++;
            cmd.retry();
        } else {
            // Phase 3: inject second click, then consume
            test_input::simulate_click(stored_x, stored_y);
            phase = 0;
            cmd.consume();
        }
    }
};

// Handle 'triple_click x y' — three clicks inside the multi-click window, for
// select-the-line. Same phase machine as double_click with one more round; the
// gap between clicks has to be long enough for each auto-release and short
// enough to stay inside MULTI_CLICK_TIME.
namespace triple_click_detail {
inline int phase = 0;
inline float stored_x = 0, stored_y = 0;

inline void reset() {
    phase = 0;
    stored_x = 0;
    stored_y = 0;
}
} // namespace triple_click_detail

struct HandleTripleClickCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("triple_click")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("triple_click requires x y arguments");
            return;
        }

        using namespace triple_click_detail;
        auto [sw, sh] = e2e_screen_size();
        float x = cmd.coord_arg(0, sw);
        float y = cmd.coord_arg(1, sh);

        if (phase == 0) {
            stored_x = x;
            stored_y = y;
            test_input::simulate_click(x, y);
            phase = 1;
            cmd.retry();
        } else if (phase == 3) {
            test_input::simulate_click(stored_x, stored_y);
            phase++;
            cmd.retry();
        } else if (phase < 6) {
            phase++;
            cmd.retry();
        } else {
            test_input::simulate_click(stored_x, stored_y);
            phase = 0;
            cmd.consume();
        }
    }
};

// Handle 'drag x1 y1 x2 y2' command
struct HandleDragCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("drag")) return;
        if (!cmd.has_args(4)) {
            cmd.fail("drag requires x1 y1 x2 y2 arguments");
            return;
        }

        auto [sw, sh] = e2e_screen_size();
        test_input::simulate_click(cmd.coord_arg(0, sw), cmd.coord_arg(1, sh));
        input_injector::set_mouse_position(cmd.coord_arg(2, sw),
                                           cmd.coord_arg(3, sh));
        cmd.consume();
    }
};

// Handle 'mouse_move x y' command
struct HandleMouseMoveCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("mouse_move")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("mouse_move requires x y arguments");
            return;
        }

        auto [sw, sh] = e2e_screen_size();
        test_input::set_mouse_position(cmd.coord_arg(0, sw),
                                       cmd.coord_arg(1, sh));
        cmd.consume();
    }
};

inline void press_mouse_at(float x, float y) {
    test_input::set_mouse_position(x, y);
    auto &m = input_injector::detail::mouse;
    m.left_down = true;
    m.just_pressed = true;
    m.press_read = false;
    // One-frame window, like click: a system that runs before this
    // handler still sees the press edge next frame if nothing read it.
    m.press_frames = 1;
    // mouse_down means HELD until mouse_up. auto_release is sticky global
    // state -- any earlier click() leaves it set, and reset_frame would
    // then let go of the button on the very next frame, so nothing could
    // be dragged.
    m.auto_release = false;
    m.active = true;
}

// Handle 'mouse_down x y' command - press mouse at position (no release).
struct HandleMouseDownCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("mouse_down")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("mouse_down requires x y arguments");
            return;
        }

        auto [sw, sh] = e2e_screen_size();
        press_mouse_at(cmd.coord_arg(0, sw), cmd.coord_arg(1, sh));
        cmd.consume();
    }
};

// Handle 'mouse_up' command - release mouse button.
struct HandleMouseUpCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("mouse_up")) return;
        test_input::simulate_mouse_release();
        cmd.consume();
    }
};

inline std::optional<int> e2e_gamepad_arg(PendingE2ECommand &cmd,
                                          bool must_be_connected) {
    const auto pad = cmd.maybe_arg_as<int>(0);
    if (!pad || !input_injector::is_valid_gamepad(*pad)) {
        cmd.fail(std::format("{}: gamepad id must be 0-{}, got '{}'", cmd.name,
                             input_injector::GAMEPAD_COUNT - 1, cmd.arg(0)));
        return std::nullopt;
    }
    if (must_be_connected && !input_injector::is_gamepad_available(*pad)) {
        cmd.fail(std::format("{}: gamepad {} is not connected, run "
                             "gamepad_connect {} first",
                             cmd.name, *pad, *pad));
        return std::nullopt;
    }
    return pad;
}

struct HandleGamepadConnectCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed()) return;
        const bool connect = cmd.is("gamepad_connect");
        if (!connect && !cmd.is("gamepad_disconnect")) return;
        const auto pad = e2e_gamepad_arg(cmd, false);
        if (!pad) return;
        input_injector::set_gamepad_available(*pad, connect);
        cmd.consume();
    }
};

struct HandleGamepadButtonCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed()) return;
        if (!cmd.is("gamepad_button") && !cmd.is("gamepad_down") &&
            !cmd.is("gamepad_up"))
            return;
        const auto pad = e2e_gamepad_arg(cmd, true);
        if (!pad) return;
        const int button = gamepad_button_from_name(cmd.arg(1));
        if (button < 0) {
            cmd.fail(std::format("{}: unknown gamepad button '{}'", cmd.name,
                                 cmd.arg(1)));
            return;
        }
        if (cmd.is("gamepad_button"))
            input_injector::tap_gamepad_button(*pad, button);
        else if (cmd.is("gamepad_down"))
            input_injector::set_gamepad_button_down(*pad, button);
        else
            input_injector::set_gamepad_button_up(*pad, button);
        cmd.consume();
    }
};

struct HandleGamepadAxisCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("gamepad_axis")) return;
        const auto pad = e2e_gamepad_arg(cmd, true);
        if (!pad) return;
        const int axis = gamepad_axis_from_name(cmd.arg(1));
        if (axis < 0) {
            cmd.fail(std::format("gamepad_axis: unknown gamepad axis '{}'",
                                 cmd.arg(1)));
            return;
        }
        const auto value = cmd.maybe_arg_as<float>(2);
        if (!value || *value < -1.f || *value > 1.f) {
            cmd.fail(std::format("gamepad_axis: value must be -1 to 1, got '{}'",
                                 cmd.arg(2)));
            return;
        }
        input_injector::set_gamepad_axis(*pad, axis, *value);
        cmd.consume();
    }
};

// Handle 'disable_animations' / 'enable_animations'.
//
// Thin wrappers over animation::set_instant, which is the real knob -- e2e is
// only one of its three callers (reduce-motion and dev iteration are the
// others), which is why it lives in the animation plugin and not here.
struct HandleAnimationModeCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed()) return;
        if (cmd.is("disable_animations")) {
            animation::set_instant(true);
            cmd.consume();
        } else if (cmd.is("enable_animations")) {
            animation::set_instant(false);
            cmd.consume();
        }
    }
};

// Handle 'pinch <delta>' command - inject a trackpad magnification delta,
// consumed by the next get_pinch_delta(). +0.01 = grow 1%, same units as
// NSEvent.magnification. Without this a pinch could ship but never be
// regression-tested, and a gesture nobody can test is one that silently breaks.
struct HandlePinchCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("pinch")) return;
        if (!cmd.has_args(1)) {
            cmd.fail("pinch requires a delta argument");
            return;
        }
        input_injector::set_pinch(cmd.arg_as<float>(0));
        cmd.consume();
    }
};

// Handle 'scroll_wheel dx dy' command - inject a synthetic mouse wheel event.
// The wheel delta is consumed by the next call to get_mouse_wheel_move_v().
// dx/dy are float values (positive = right/up in natural scrolling).
struct HandleScrollWheelCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("scroll_wheel")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("scroll_wheel requires dx dy arguments");
            return;
        }
        float dx = cmd.arg_as<float>(0);
        float dy = cmd.arg_as<float>(1);
        input_injector::set_mouse_wheel(dx, dy);
        cmd.consume();
    }
};


// Real input, over wall time (gap #667, native_input.h for the bargain).
//
//   native_mode on|off
//   native_press x y
//   native_drag_to x y [steps]
//   native_release
//   native_restore_cursor
//   native_file_drag <from x> <from y> <to x> <to y> <path...>
//
// A person does not move the pointer in one frame and neither does a script
// here: the press, every step of the drag and the release are separated by
// real milliseconds, because the defects worth catching live in that spacing
// -- a drag manager that has not caught up, a frame loop that skips the
// intermediate positions, a candidate the first system to see the press
// already spent. Commands hold themselves open with start_running, so the app
// keeps rendering between events exactly as it would under a hand, and a
// cancelled one lets go of the button and puts the cursor back.
//
// Press, drag and release are separate commands because a script asserts the
// preview between them. The file drag is one, because its source is another
// process with its own timing and a script should not be able to forget to
// wait for it. Its source window is placed where the script says, overlapping
// the app the way a file manager window overlaps whatever it is dragged onto.
struct HandleNativeInputCommands : System<PendingE2ECommand> {
    using Clock = std::chrono::steady_clock;
    Clock::time_point stage_at_{};
    int stage_ = 0;
    int step_ = 0;
    float from_x_ = 0.f, from_y_ = 0.f, to_x_ = 0.f, to_y_ = 0.f;
    // The running release callback fires on completion too, and a press
    // that completed is a button somebody is still holding on purpose.
    bool finished_ = false;
    void finish(PendingE2ECommand &cmd) {
        finished_ = true;
        cmd.consume();
    }

    double stage_ms() const {
        return std::chrono::duration<double, std::milli>(Clock::now() - stage_at_)
            .count();
    }
    void next_stage(int stage) {
        stage_ = stage;
        step_ = 0;
        stage_at_ = Clock::now();
    }
    // One interpolated step every 50ms. True once the last step has had 150ms
    // to land, so the caller never releases into a stale frame.
    bool drag_steps(int steps) {
        while (step_ < steps && stage_ms() >= step_ * 50.0) {
            ++step_;
            const float f = static_cast<float>(step_) / static_cast<float>(steps);
            native_input::cg_mouse(2, from_x_ + (to_x_ - from_x_) * f,
                                   from_y_ + (to_y_ - from_y_) * f);
        }
        return step_ >= steps && stage_ms() >= steps * 50.0 + 150.0;
    }

    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed())
            return;
        if (cmd.is("native_mode")) {
            if (!cmd.has_args(1) || (cmd.arg(0) != "on" && cmd.arg(0) != "off")) {
                cmd.fail("native_mode requires on|off");
                return;
            }
            if (auto why = native_input::set_mode(cmd.arg(0) == "on")) {
                cmd.fail(*why);
                return;
            }
            cmd.consume();
            return;
        }
        const bool press = cmd.is("native_press");
        const bool drag = cmd.is("native_drag_to");
        const bool release = cmd.is("native_release");
        const bool restore = cmd.is("native_restore_cursor");
        const bool file = cmd.is("native_file_drag");
        if (!press && !drag && !release && !restore && !file)
            return;
        if (!native_input::mode_on()) {
            cmd.fail("a real drag needs `native_mode on` in a windowed run: "
                     "the injected pointer never reaches the window server");
            return;
        }
        if (restore) {
            native_input::restore_cursor_position();
            cmd.consume();
            return;
        }
        auto [sw, sh] = e2e_screen_size();
        if (cmd.frames_alive == 0) {
            finished_ = false;
            cmd.start_running(20.0f, [this] {
                if (!finished_)
                    native_input::abort_gesture();
            });
            next_stage(0);
            if (press) {
                if (native_input::cursor_down() || !cmd.has_args(2)) {
                    cmd.fail("native_press requires x y, button up");
                    return;
                }
                to_x_ = cmd.coord_arg(0, sw);
                to_y_ = cmd.coord_arg(1, sh);
                native_input::cg_mouse(0, to_x_, to_y_);
            } else if (drag) {
                if (!native_input::cursor_down() || !cmd.has_args(2)) {
                    cmd.fail("native_drag_to requires x y [steps], after a press");
                    return;
                }
                from_x_ = native_input::cursor().first;
                from_y_ = native_input::cursor().second;
                to_x_ = cmd.coord_arg(0, sw);
                to_y_ = cmd.coord_arg(1, sh);
            } else if (release) {
                if (!native_input::cursor_down()) {
                    cmd.fail("native_release with no button down");
                    return;
                }
                native_input::cg_mouse(3, native_input::cursor().first,
                                       native_input::cursor().second);
            } else if (file) {
                if (native_input::cursor_down() || !cmd.has_args(5)) {
                    cmd.fail("native_file_drag requires <from x> <from y> "
                             "<to x> <to y> <path...>, button up");
                    return;
                }
                from_x_ = cmd.coord_arg(0, sw);
                from_y_ = cmd.coord_arg(1, sh);
                to_x_ = cmd.coord_arg(2, sw);
                to_y_ = cmd.coord_arg(3, sh);
                std::string paths;
                for (std::size_t i = 4; i < cmd.args.size(); ++i) {
                    std::error_code ec;
                    const std::filesystem::path path =
                        std::filesystem::absolute(cmd.args[i], ec);
                    if (!std::filesystem::is_regular_file(path)) {
                        cmd.fail(std::format("native_file_drag: no file at {}",
                                             path.string()));
                        return;
                    }
                    paths += (paths.empty() ? "" : "\n") + path.string();
                }
                if (!native_input::file_source_start(paths, from_x_, from_y_)) {
                    cmd.fail("native_file_drag: could not start the drag "
                             "source process -- main has to call "
                             "testing::native_input::maybe_run_drag_source "
                             "first");
                    return;
                }
            }
        }
        cmd.report_progress(
            std::format("{} stage {} step {}", cmd.name, stage_, step_));
        if (press) {
            if (stage_ == 0 && stage_ms() >= 90.0) {
                native_input::cg_mouse(1, to_x_, to_y_);
                next_stage(1);
            } else if (stage_ == 1 && stage_ms() >= 120.0) {
                finish(cmd);
            }
            return;
        }
        if (drag) {
            const int steps =
                cmd.has_args(3) ? std::max(1, std::atoi(cmd.arg(2).c_str())) : 18;
            if (drag_steps(steps))
                finish(cmd);
            return;
        }
        if (release) {
            if (stage_ms() >= 150.0)
                finish(cmd);
            return;
        }
        // The file drag: source up, press it, drag across, hover where the
        // drop would land, let go, then read what AppKit told the source.
        if (stage_ == 0) {
            if (native_input::file_source_ready()) {
                native_input::cg_mouse(0, from_x_, from_y_);
                next_stage(1);
            } else if (stage_ms() > 6000.0) {
                native_input::file_source_stop();
                cmd.fail("native_file_drag: the drag source never came up");
            }
        } else if (stage_ == 1 && stage_ms() >= 120.0) {
            native_input::cg_mouse(1, from_x_, from_y_);
            next_stage(2);
        } else if (stage_ == 2) {
            if (stage_ms() >= 120.0)
                next_stage(3);
        } else if (stage_ == 3) {
            if (drag_steps(24))
                next_stage(4);
        } else if (stage_ == 4 && stage_ms() >= 700.0) {
            native_input::cg_mouse(3, to_x_, to_y_);
            next_stage(5);
        } else if (stage_ == 5) {
            if (auto result = native_input::file_source_finished()) {
                native_input::file_source_stop();
                // The other process stays in front, as it does for a person.
                // Reactivating here would hide the first press that follows,
                // which is exactly the press an inactive canvas used to eat.
                if (!result->starts_with("operation=1 ")) {
                    cmd.fail(std::format(
                        "native_file_drag: AppKit ended the session with "
                        "'{}' -- the destination never took the drop "
                        "(operation=1 is copy)",
                        *result));
                    return;
                }
                finish(cmd);
            } else if (stage_ms() > 6000.0) {
                native_input::file_source_stop();
                cmd.fail("native_file_drag: the source session never ended");
            }
        }
    }
};

// Handle 'drag_to x1 y1 x2 y2' command - multi-frame press→move→release.
// Spreads the operation across 3 frames so UI systems see proper state
// transitions (just_pressed on frame 1, held+moved on frame 2, released on
// frame 3).
struct HandleDragToCommand : System<PendingE2ECommand> {
    int phase = 0;  // 0=press, 1=move, 2=release
    int owner_line = -1;

    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("drag_to")) return;
        if (!cmd.has_args(4)) {
            cmd.fail("drag_to requires x1 y1 x2 y2 arguments");
            return;
        }

        // Keyed on the line, not is_retry: reset_retry() clears Retry back to
        // Ready every frame, so is_retry() reset the phase on every frame and
        // the drag pressed forever without ever moving or releasing.
        if (owner_line != cmd.line_number) {
            owner_line = cmd.line_number;
            phase = 0;
        }

        auto [sw, sh] = e2e_screen_size();

        switch (phase) {
            case 0: {
                // Frame 0: press at start position
                float x1 = cmd.coord_arg(0, sw);
                float y1 = cmd.coord_arg(1, sh);
                press_mouse_at(x1, y1);
                phase = 1;
                cmd.retry();  // Mark as in-progress so unknown handler skips it
                break;
            }
            case 1: {
                // Frame 1: move to end position (mouse still held)
                float x2 = cmd.coord_arg(2, sw);
                float y2 = cmd.coord_arg(3, sh);
                test_input::set_mouse_position(x2, y2);
                phase = 2;
                cmd.retry();  // Mark as in-progress so unknown handler skips it
                break;
            }
            case 2:
                // Frame 2: release
                test_input::simulate_mouse_release();
                phase = 0;  // reset for next drag_to command
                cmd.consume();
                break;
            default:
                break;
        }
    }
};

// Handle 'wait N' command - waits N seconds (timing handled by E2ERunner)
struct HandleWaitCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("wait")) return;
        cmd.consume();  // Wait timing is handled by E2ERunner
    }
};

// Handle 'wait_frames N' command - waits N frames (timing handled by E2ERunner)
struct HandleWaitFramesCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("wait_frames")) return;
        cmd.consume();  // Wait timing is handled by E2ERunner
    }
};

struct HandleWaitWallCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("wait_wall")) return;
        if (!cmd.wall_deadline) {
            cmd.fail("wait_wall dispatched without a wall deadline");
            return;
        }
        if (std::chrono::steady_clock::now() < *cmd.wall_deadline)
            cmd.retry();
        else
            cmd.consume();
    }
};

// Handle 'expect_text "text"' command - checks visible text
// This command retries across frames until text is found or timeout occurs
struct HandleExpectTextCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() ||
            (!cmd.is("expect_text") && !cmd.is("expect_text_fully_visible"))) return;
        if (cmd.args.empty()) {
            cmd.fail(cmd.name + " requires argument");
            return;
        }

        if (render_checkpoint_pending(cmd)) return;
        auto &registry = VisibleTextRegistry::instance();
        if (cmd.is("expect_text_fully_visible")
                ? registry.contains_fully_visible(cmd.args[0])
                : registry.contains(cmd.args[0])) {
            cmd.consume();
        } else {
            // Mark for retry - text might appear after rendering
            cmd.retry();
        }
    }
};

// Handle 'expect_text_i "text"' - expect_text, ignoring case.
//
// A separate command rather than a flag on expect_text: a flag means parsing
// optional args, and `expect_text_i "start"` reads better in a script than
// `expect_text "start" --ignore-case`.
struct HandleExpectTextInsensitiveCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("expect_text_i")) return;
        if (cmd.args.empty()) {
            cmd.fail("expect_text_i requires argument");
            return;
        }

        if (render_checkpoint_pending(cmd)) return;
        if (VisibleTextRegistry::instance().contains_ignoring_case(
                cmd.args[0])) {
            cmd.consume();
        } else {
            cmd.retry(); // text may appear after rendering
        }
    }
};

// Handle 'expect_no_text "text"' command - asserts text is NOT visible
// Succeeds immediately if text is absent. Retries a few frames to allow
// rendering to settle, then succeeds if still absent.
struct HandleExpectNoTextCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("expect_no_text")) return;
        if (cmd.args.empty()) {
            cmd.fail("expect_no_text requires argument");
            return;
        }

        // The render pass fills the registry and runs after the handlers, so
        // what is in there now predates this command: absence would mean
        // "nothing rendered yet" and a hit would mean "visible before my
        // command ran". Wait for a render either way -- counted by the
        // registry's generation, not by frames, because an app is free to tick
        // many times per rendered frame and only a render refills it.
        auto &registry = VisibleTextRegistry::instance();
        const long long gen = static_cast<long long>(registry.generation());
        if (cmd.seen_render < 0) {
            cmd.seen_render = gen;
            cmd.retry();
            return;
        }
        if (cmd.seen_render == gen || registry.get_all().empty()) {
            cmd.retry();
            return;
        }
        if (registry.contains(cmd.args[0])) {
            // Name the label that matched: this is a substring test, so the
            // hit is often some longer string nobody was thinking about.
            std::string matched;
            for (const std::string &t : registry.get_texts()) {
                if (t.find(cmd.args[0]) != std::string::npos) {
                    matched = t;
                    break;
                }
            }
            cmd.retry_with(std::format(
                "expect_no_text: '{}' still visible but should not be "
                "(matched label '{}')",
                cmd.args[0], matched));
            return;
        }
        cmd.consume();
    }
};

struct HandleNamedCommand : System<PendingE2ECommand> {
    using Fn = std::function<void(PendingE2ECommand &)>;
    std::string name;
    Fn fn;
    HandleNamedCommand(std::string n, Fn f)
        : name(std::move(n)), fn(std::move(f)) {}
    bool warned_shadowed = false;
    void for_each_with(Entity &, PendingE2ECommand &cmd, float) override {
        if (!cmd.is(name)) return;
        if (!cmd.is_consumed()) {
            fn(cmd);
            return;
        }
        // The runner may have cancelled it this frame, after this handler
        // ran it for a while. That isn't shadowing.
        if (cmd.was_cancelled() || warned_shadowed) return;
        warned_shadowed = true;
        log_warn("[E2E] '{}' was consumed by a handler that runs before the "
                 "register_command for it, so yours never ran. A built-in may "
                 "now own this name; call register_command before "
                 "register_builtin_handlers to keep it.",
                 name);
    }
};

inline void register_command(SystemManager &sm, std::string name,
                             HandleNamedCommand::Fn fn) {
    sm.register_update_system(
        std::make_unique<HandleNamedCommand>(std::move(name), std::move(fn)));
}

template <typename... Args, typename Fn>
    requires(sizeof...(Args) > 0 &&
             std::invocable<Fn &, PendingE2ECommand &, Args...>)
inline void register_command(SystemManager &sm, std::string name, Fn fn) {
    register_command(sm, name, [name, fn = std::move(fn)](
                                   PendingE2ECommand &cmd) mutable {
        constexpr size_t arity = sizeof...(Args);
        if (cmd.args.size() != arity) {
            cmd.fail(std::format("{} takes {} argument{}, got {}", name, arity,
                                 arity == 1 ? "" : "s", cmd.args.size()));
            return;
        }
        [&]<size_t... I>(std::index_sequence<I...>) {
            std::tuple<std::optional<Args>...> parsed{
                cmd.template maybe_arg_as<Args>(I)...};
            size_t bad = arity;
            ((bad = (bad == arity && !std::get<I>(parsed)) ? I : bad), ...);
            if (bad != arity) {
                cmd.fail(std::format("{}: cannot parse argument {} '{}'", name,
                                     bad + 1, cmd.arg(bad)));
                return;
            }
            fn(cmd, std::move(*std::get<I>(parsed))...);
        }(std::index_sequence_for<Args...>{});
    });
}

// Handle 'screenshot name' command - takes screenshot
using ScreenshotFn = std::function<bool(const std::string &)>;

template <typename F> ScreenshotFn as_screenshot_fn(F fn) {
    if constexpr (requires { static_cast<bool>(fn); }) {
        if (!static_cast<bool>(fn)) return {};
    }
    if constexpr (std::is_void_v<std::invoke_result_t<F &, const std::string &>>)
        return [fn = std::move(fn)](const std::string &name) mutable {
            fn(name);
            return true;
        };
    else
        return ScreenshotFn(std::move(fn));
}

inline void take_screenshot(const ScreenshotFn &fn, PendingE2ECommand &cmd) {
    if (fn && !cmd.args.empty() && !fn(cmd.args[0])) {
        cmd.fail(std::format("screenshot '{}' failed to capture", cmd.args[0]));
        return;
    }
    cmd.consume();
}

struct HandleScreenshotCommand : System<PendingE2ECommand> {
    template <typename F>
    explicit HandleScreenshotCommand(F fn)
        : screenshot_fn_(as_screenshot_fn(std::move(fn))) {}
    template <typename F, typename G>
    HandleScreenshotCommand(F fn, G presented_fn)
        : screenshot_fn_(as_screenshot_fn(std::move(fn))),
          presented_screenshot_fn_(as_screenshot_fn(std::move(presented_fn))) {}

    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed()) return;
        if (cmd.is("screenshot")) {
            take_screenshot(screenshot_fn_, cmd);
        } else if (cmd.is("screenshot_fresh")) {
            if (!cmd.has_args(1) || cmd.args[0].empty()) {
                cmd.fail("screenshot_fresh requires a name");
                return;
            }
            const ScreenshotFn &fn = presented_screenshot_fn_
                                         ? presented_screenshot_fn_
                                         : screenshot_fn_;
            if (!fn) {
                cmd.fail("screenshot_fresh: no screenshot callback registered");
                return;
            }
            const long long gen = static_cast<long long>(
                VisibleTextRegistry::instance().generation());
            if (cmd.seen_render < 0) {
                cmd.seen_render = gen;
                cmd.retry();
                return;
            }
            if (cmd.seen_render == gen) {
                cmd.retry();
                return;
            }
            take_screenshot(fn, cmd);
        } else if (cmd.is("screenshot_presented")) {
            if (!presented_screenshot_fn_)
                cmd.fail("screenshot_presented: no presented-frame "
                         "screenshot callback registered");
            else
                take_screenshot(presented_screenshot_fn_, cmd);
        }
    }

   private:
    ScreenshotFn screenshot_fn_;
    ScreenshotFn presented_screenshot_fn_;
};

// Handle 'reset_test_state' command - resets test state between tests
// Clears the visible text registry and resets all injected input
struct HandleResetTestStateCommand : System<PendingE2ECommand> {
    using ResetFn = std::function<void()>;

    explicit HandleResetTestStateCommand(ResetFn fn = nullptr)
        : on_reset_(std::move(fn)) {}

    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("reset_test_state")) return;

        if (on_reset_) {
            on_reset_();
        }
        test_input::reset_all();
        key_release_detail::reset();
        resize_steps_detail::reset();
        double_click_detail::reset();
        triple_click_detail::reset();
        shift_tab_detail::reset();
        VisibleTextRegistry::instance().clear();
        cmd.consume();
    }

   private:
    ResetFn on_reset_;
};

inline void apply_e2e_resize(int w, int h) {
    auto *pcr = EntityHelper::get_singleton_cmp<
        window_manager::ProvidesCurrentResolution>();
    if (pcr) {
        pcr->current_resolution.width = w;
        pcr->current_resolution.height = h;
        pcr->should_refetch =
            false;
    }
    window_manager::set_window_size(w, h);
}

// Handle 'resize w h' command - resizes the window/viewport
// Updates ProvidesCurrentResolution singleton and calls set_window_size().
// Screen systems will pick up the new dimensions on the next frame.
struct HandleResizeCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("resize")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("resize requires width height arguments");
            return;
        }

        int w = cmd.arg_as<int>(0);
        int h = cmd.arg_as<int>(1);

        if (w <= 0 || h <= 0) {
            cmd.fail(std::format("resize: invalid dimensions {}x{}", w, h));
            return;
        }

        apply_e2e_resize(w, h);
        cmd.consume();
    }
};

struct HandleResizeStepsCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("resize_steps")) return;
        if (!cmd.has_args(3)) {
            cmd.fail("resize_steps requires width height steps arguments");
            return;
        }
        const int w = cmd.arg_as<int>(0);
        const int h = cmd.arg_as<int>(1);
        const int steps = cmd.arg_as<int>(2);
        if (w <= 0 || h <= 0 || steps <= 0) {
            cmd.fail(std::format(
                "resize_steps: invalid target {}x{} in {} steps", w, h,
                steps));
            return;
        }

        using namespace resize_steps_detail;
        if (step == 0) {
            auto [sw, sh] = e2e_screen_size();
            start_w = static_cast<int>(sw);
            start_h = static_cast<int>(sh);
        }
        step++;
        const auto at = [](int from, int to, int i, int n) {
            return static_cast<int>(std::round(
                from + (to - from) * (static_cast<double>(i) / n)));
        };
        apply_e2e_resize(at(start_w, w, step, steps),
                         at(start_h, h, step, steps));
        if (step < steps) {
            cmd.retry();
        } else {
            reset();
            cmd.consume();
        }
    }
};

struct HandleWaitResizedCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("wait_resized")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("wait_resized requires width height arguments");
            return;
        }
        const int w = cmd.arg_as<int>(0);
        const int h = cmd.arg_as<int>(1);
        if (w <= 0 || h <= 0) {
            cmd.fail(std::format("wait_resized: invalid dimensions {}x{}", w,
                                 h));
            return;
        }

        auto *pcr = EntityHelper::get_singleton_cmp<
            window_manager::ProvidesCurrentResolution>();
        if (!pcr || pcr->width() != w || pcr->height() != h) {
            cmd.seen_render = -1;
            cmd.retry_with(std::format(
                "wait_resized: resolution is {}, expected {}x{}",
                pcr ? std::format("{}x{}", pcr->width(), pcr->height())
                    : std::string("unset"),
                w, h));
            return;
        }
        const auto drawable = window_manager::fetch_raw_window_size();
        if (drawable.width != w || drawable.height != h) {
            cmd.seen_render = -1;
            cmd.retry_with(std::format(
                "wait_resized: drawable is {}x{}, expected {}x{}",
                drawable.width, drawable.height, w, h));
            return;
        }
        auto &registry = VisibleTextRegistry::instance();
        const long long gen = static_cast<long long>(registry.generation());
        if (cmd.seen_render < 0) {
            cmd.seen_render = gen;
            cmd.retry_with(std::format(
                "wait_resized: {}x{} reached but no frame presented at "
                "that size yet",
                w, h));
            return;
        }
        if (gen == cmd.seen_render) {
            cmd.retry_with(std::format(
                "wait_resized: {}x{} reached but no frame presented at "
                "that size yet",
                w, h));
            return;
        }
        cmd.consume();
    }
};

struct HandleExpectWindowSizeCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("expect_window_size")) return;
        if (!cmd.has_args(2)) {
            cmd.fail("expect_window_size requires width height arguments");
            return;
        }
        const int w = cmd.arg_as<int>(0);
        const int h = cmd.arg_as<int>(1);
        if (w <= 0 || h <= 0) {
            cmd.fail(std::format("expect_window_size: invalid dimensions {}x{}",
                                 w, h));
            return;
        }
        auto *pcr = EntityHelper::get_singleton_cmp<
            window_manager::ProvidesCurrentResolution>();
        if (!pcr) {
            cmd.retry_with("expect_window_size: resolution singleton unset");
            return;
        }
        cmd.expect(pcr->width() == w && pcr->height() == h,
                   std::format("expect_window_size: is {}x{}, expected {}x{}",
                               pcr->width(), pcr->height(), w, h));
    }
};

// Handle 'assert_no_overflow' command - checks that all rendered UI elements
// fit within the current viewport AND that text content fits its containers.
// Checks three things:
//   1. Element rects within viewport bounds
//   2. Text content fits its containing element (no truncation)
//   3. Text content doesn't extend past viewport (if element is near edge)
// Fails with a list of violating elements.
struct HandleAssertNoOverflowCommand : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        // Two names, one walk. assert_no_overflow keeps meaning what it has
        // always meant, the viewport and text checks, because changing that
        // silently changes every script in every project that calls it.
        // assert_within_parents adds the containment question, which is the
        // one the older name sounds like it answers and does not.
        const bool check_parents = cmd.is("assert_within_parents");
        if (cmd.is_consumed() ||
            (!cmd.is("assert_no_overflow") && !check_parents))
            return;
        if (render_checkpoint_pending(cmd)) return;

        auto [vw, vh] = e2e_screen_size();
        // Same reason the parent tolerance scales: a full-width element snaps
        // up to the grid and can sit a unit past the edge with nothing wrong,
        // and the unit grows with screen height. A fixed 2px meant the check
        // got stricter the larger the window.
        const float e2e_grid_unit = std::max(
            1.f, std::round(4.f * (static_cast<float>(vh) / 720.f)));
        const float TOLERANCE = e2e_grid_unit;
        constexpr float TEXT_TOLERANCE =
            4.0f;  // extra tolerance for text fitting

        auto *font_mgr = EntityHelper::get_singleton_cmp<ui::FontManager>();

        // Don't use force_merge: only check entities that completed layout
        // pipeline
        auto &ui_coll = ui::UICollectionHolder::get().collection;
        auto all_ui =
            EntityQuery(ui_coll).whereHasComponent<ui::UIComponent>().gen();

        std::vector<std::string> violations;
        for (Entity &entity : all_ui) {
            auto &cmp = entity.get<ui::UIComponent>();
            if (!cmp.was_rendered_to_screen || cmp.should_hide) continue;
            auto rect = cmp.rect();
            if (rect.width < 1.0f || rect.height < 1.0f) continue;
            // Skip elements that haven't been laid out yet (default computed =
            // -1)
            if (cmp.computed[ui::Axis::X] < 0 || cmp.computed[ui::Axis::Y] < 0)
                continue;

            // Anything inside a scroller is off-screen by design as soon as
            // it is scrolled past, so the viewport question does not apply to
            // it. The parent check below skips a scrolling parent for the same
            // reason, but only the immediate one: a row nested three deep in a
            // scroll view still has to be measured against something.
            bool inside_scroller = false;
            for (int pid = cmp.parent; pid >= 0;) {
                OptEntity anc = ui::UICollectionHolder::getEntityForID(pid);
                if (!anc.valid() || !anc.asE().has<ui::UIComponent>()) break;
                Entity &ae = anc.asE();
                if (ae.has<ui::HasScrollView>() ||
                    ae.has<ui::HasClipChildren>()) {
                    inside_scroller = true;
                    break;
                }
                pid = ae.get<ui::UIComponent>().parent;
            }

            // --- Check 1: element rect outside viewport ---
            bool rect_out = !inside_scroller &&
                            ((rect.x < -TOLERANCE) || (rect.y < -TOLERANCE) ||
                             (rect.x + rect.width > vw + TOLERANCE) ||
                             (rect.y + rect.height > vh + TOLERANCE));

            // --- Check 1b: element outside its PARENT's content box ---
            // The viewport check above answers "is it on screen", which is not
            // the question the command's name asks. A row overflowing a panel
            // in the middle of the screen passed it. On a real report of
            // "many buttons are going outside the bounds" the viewport check
            // named 1 of 55.
            //
            // Overflow is legitimate in three places, so they are skipped
            // rather than reported: a scrolling or clipping parent (that is
            // what scrolling is), an absolutely positioned child (menus and
            // popovers are placed outside their parent on purpose), and the
            // root, which has no parent to be inside of.
            bool parent_out = false;
            std::string parent_detail;
            if (check_parents && !rect_out && !cmp.absolute && cmp.parent >= 0) {
                OptEntity parent_opt =
                    ui::UICollectionHolder::getEntityForID(cmp.parent);
                if (parent_opt.valid() &&
                    parent_opt.asE().has<ui::UIComponent>()) {
                    Entity &pe = parent_opt.asE();
                    auto &pc = pe.get<ui::UIComponent>();
                    const bool parent_contains_overflow =
                        pe.has<ui::HasScrollView>() ||
                        pe.has<ui::HasClipChildren>();
                    auto pr = pc.rect();
                    if (!parent_contains_overflow && pr.width >= 1.f &&
                        pr.height >= 1.f) {
                        const float l = pr.x + pc.computed_padd[ui::Axis::left];
                        const float t = pr.y + pc.computed_padd[ui::Axis::top];
                        const float r = pr.x + pr.width -
                                        pc.computed_padd[ui::Axis::right];
                        const float b = pr.y + pr.height -
                                        pc.computed_padd[ui::Axis::bottom];
                        // Looser than the viewport check on purpose, and it
                        // has to scale. Sizes and positions snap to the grid;
                        // padding does not, so the content box is off-grid
                        // while the child in it is on-grid, and the child can
                        // sit up to a grid unit past the edge with nothing
                        // wrong. Size and position round separately, and again
                        // at each level of nesting, so the budget is two units.
                        //
                        // The unit scales with screen height, so a fixed 4px
                        // was right at 720p and too tight at 1080p, where it
                        // called 124 roundings across 22 screens overflow.
                        // That also means overflow smaller than two units does
                        // not get reported here.
                        const float PARENT_TOLERANCE = 2.f * e2e_grid_unit;
                        if (rect.x < l - PARENT_TOLERANCE ||
                            rect.y < t - PARENT_TOLERANCE ||
                            rect.x + rect.width > r + PARENT_TOLERANCE ||
                            rect.y + rect.height > b + PARENT_TOLERANCE) {
                            parent_out = true;
                            parent_detail = std::format(
                                " (outside parent content box "
                                "{:.0f},{:.0f} {:.0f}x{:.0f})",
                                l, t, r - l, b - t);
                        }
                    }
                }
            }

            // --- Check 2: text truncation (text wider than container) ---
            // Skip text check for elements at origin (0,0) - likely
            // stale/unprocessed.
            // Skip elements with TextOverflow::Ellipsis since they
            // intentionally handle overflow via truncation.
            bool text_truncated = false;
            std::string text_detail;
            if (entity.has<ui::HasLabel>() && font_mgr &&
                entity.get<ui::HasLabel>().text_overflow !=
                    ui::TextOverflow::Ellipsis &&
                (rect.x > 0.5f || rect.y > 0.5f)) {
                auto &label = entity.get<ui::HasLabel>();
                if (!label.label.empty() && label.label.length() > 1) {
                    std::string fname = cmp.font_name;
                    if (fname == ui::UIComponent::UNSET_FONT ||
                        fname == ui::UIComponent::DEFAULT_FONT) {
                        fname = font_mgr->active_font;
                    }
                    if (font_mgr->fonts.contains(fname)) {
                        Font font = font_mgr->fonts.at(fname);
                        float font_size = cmp.font_size.value;
                        if (font_size < 1.0f) font_size = 14.0f;

                        // Wrapped text is meant to be wider than the box on
                        // one line, so measuring the whole label calls every
                        // wrap a violation. What cannot fit is a single word.
                        const bool wraps = label.text_overflow ==
                                           ui::TextOverflow::Wrap;
                        Vector2Type text_sz{};
                        if (wraps) {
                            std::istringstream words(label.label);
                            std::string word;
                            while (words >> word) {
                                auto w = measure_text(font, word.c_str(),
                                                      font_size, 1.0f);
                                text_sz.x = std::max(text_sz.x, w.x);
                            }
                        } else {
                            text_sz = measure_text(font, label.label.c_str(),
                                                   font_size, 1.0f);
                        }
                        // The squeeze is measurement, so a text-sized box
                        // around squeezed type is narrower on purpose.
                        // WM's text effects lab caught this check calling
                        // SPECTRE at 0.55 a truncation.
                        text_sz.x *= label.effects().scale_x();

                        // Text wider than container = truncation
                        if (text_sz.x > rect.width + TEXT_TOLERANCE) {
                            text_truncated = true;
                            std::string label_preview =
                                label.label.length() > 25
                                    ? label.label.substr(0, 25) + "..."
                                    : label.label;
                            text_detail = std::format(
                                " (text \"{}\" needs {:.0f}px but "
                                "container is {:.0f}px wide)",
                                label_preview, text_sz.x, rect.width);
                        }
                    }
                }
            }

            if (!rect_out && !parent_out && !text_truncated) continue;

            std::string name;
            if (entity.has<ui::UIComponentDebug>()) {
                name = entity.get<ui::UIComponentDebug>().name();
            } else if (entity.has<ui::HasLabel>()) {
                name = "\"" + entity.get<ui::HasLabel>().label + "\"";
            } else {
                name = "entity_" + std::to_string(entity.id);
            }

            const char *reason =
                rect_out ? "RECT" : (parent_out ? "PARENT" : "TEXT");
            violations.push_back(std::format(
                "  [{}] {} at ({:.0f},{:.0f}) size {:.0f}x{:.0f}{}{}", reason,
                name, rect.x, rect.y, rect.width, rect.height, parent_detail,
                text_detail));
        }

        if (!violations.empty()) {
            std::string msg = std::format(
                "{}: {} violation(s) at {:.0f}x{:.0f}:\n", cmd.name,
                violations.size(), vw, vh);
            for (auto &v : violations) msg += v + "\n";
            cmd.fail(msg);
        } else {
            cmd.consume();
        }
    }
};

// Fail on unhandled commands (runs after all other handlers)
struct HandleUnknownCommand : System<PendingE2ECommand> {
    std::set<std::string> handled_elsewhere;

    HandleUnknownCommand() = default;
    explicit HandleUnknownCommand(std::set<std::string> elsewhere)
        : handled_elsewhere(std::move(elsewhere)) {}

    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || cmd.is_retry() || cmd.is_running())
            return;  // A handler owns these, or already finished them
        if (handled_elsewhere.contains(cmd.name)) {
            cmd.retry_with(std::format(
                "'{}' waited for a state that handles it", cmd.name));
            return;
        }

        // State the observation, then the likely causes. Asserting "typo or
        // registration order" as the only two sends the reader to audit their
        // own register_* calls even when the handler is one the library owns
        // and forgot to register.
        cmd.fail(std::format(
            "No handler consumed '{}'. Either a typo, a handler registered "
            "after register_unknown_handler()/register_all_handlers() (custom "
            "handlers must come before those), or a command the library "
            "defines but does not register.",
            cmd.name));
    }
};

// Global error counter for tracking command failures
namespace detail {
inline std::atomic<int> &command_error_count() {
    static std::atomic<int> count{0};
    return count;
}
}  // namespace detail

inline int get_command_error_count() { return detail::command_error_count(); }
inline void reset_command_error_count() { detail::command_error_count() = 0; }

// Cleanup system - removes processed command entities (runs last)
struct E2ECommandCleanupSystem : System<PendingE2ECommand> {
    virtual void for_each_with(Entity &e, PendingE2ECommand &cmd,
                               float dt) override {
        if (cmd.was_cancelled()) {
            e.cleanup = true;
            return;
        }
        // A running command owns its lifecycle. It doesn't get the 30-frame
        // check timeout, a name whitelist, or wait_until rearming, and its
        // release runs through fail() when the budget runs out.
        if (cmd.is_running()) {
            if (!cmd.tick_running(dt)) return;
            const std::string error_msg = std::format(
                "Command '{}'{} timed out after {}s running ({} frames); {}",
                cmd.name,
                cmd.args.empty()
                    ? std::string{}
                    : std::format(" ('{}')", cmd.args[0]),
                cmd.running_timeout_seconds, cmd.frames_alive,
                cmd.last_progress.empty()
                    ? std::string{"no progress reported"}
                    : cmd.last_progress);
            cmd.fail(error_msg);
            detail::command_error_count()++;
            log_warn("[TIMEOUT] {} (line {}): {}", cmd.name, cmd.line_number,
                     error_msg);
            e.cleanup = true;
            return;
        }
        if (cmd.wait_until_seconds > 0.f && !cmd.has_started_running() &&
            !retry_wait_until(cmd, dt))
            return;
        if (cmd.is_consumed()) {
            // Track failures before cleanup
            if (!cmd.succeeded()) {
                detail::command_error_count()++;
                log_warn("[E2E ERROR] {} (line {}): {}", cmd.name,
                         cmd.line_number, cmd.error_message);
            }
            e.cleanup = true;
            return;
        }

        // Check for command timeout (wait commands are exempt)
        if (!cmd.is_wait_command() && cmd.tick_frame()) {
            std::string error_msg;
            const bool is_text_assertion = cmd.name == "expect_text" ||
                                           cmd.name == "expect_text_fully_visible" ||
                                           cmd.name == "expect_text_i" ||
                                           cmd.name == "expect_no_text";
            if (is_text_assertion && !cmd.args.empty()) {
                // One label per line, untruncated: a 200-char cap prints the
                // same first dozen labels for every failure on a given screen,
                // so the evidence stops distinguishing the failures.
                const auto texts = VisibleTextRegistry::instance().get_texts();
                std::string visible;
                for (const auto &t : texts) visible += std::format("\n  | {}", t);
                error_msg = std::format(
                    "Text not found: '{}'. Visible ({}):{}", cmd.args[0],
                    texts.size(), texts.empty() ? " (empty)" : visible);
            } else if (!cmd.last_mismatch.empty()) {
                // A retry_with() assertion: the last mismatch says more than
                // the generic timeout, and it is the evaluation closest to
                // the failure.
                error_msg = std::format("{} (timed out after {} frames)",
                                        cmd.last_mismatch,
                                        PendingE2ECommand::MAX_FRAMES);
            } else {
                // Name what the command was about. Without this, four
                // assertions against one missing element produce four
                // identical lines and the reader has to count script lines.
                error_msg = std::format(
                    "Command '{}'{} timed out after {} frames", cmd.name,
                    cmd.args.empty() ? std::string{}
                                     : std::format(" ('{}')", cmd.args[0]),
                    PendingE2ECommand::MAX_FRAMES);
                // No handler ever retried it: most likely its handler is
                // registered on another SystemManager, or not at all.
                if (!cmd.recognised)
                    error_msg += "; nothing consumed or retried it, is its "
                                 "handler registered on this SystemManager?";
            }
            cmd.fail(error_msg);
            detail::command_error_count()++;
            log_warn("[TIMEOUT] {} (line {}): {}", cmd.name, cmd.line_number,
                     error_msg);
            e.cleanup = true;
            return;
        }

        // Reset retry state so command can be re-evaluated next frame
        cmd.reset_retry();
    }

   private:
    // wait_until: spend the budget, and while any is left treat a failure or
    // a stall as "not yet". Returns false when the command was rearmed and
    // must not be cleaned up or timed out this frame.
    static bool retry_wait_until(PendingE2ECommand &cmd, float dt) {
        if (cmd.is_consumed() && cmd.succeeded()) return true;
        const bool expired =
            cmd.wall_deadline
                ? std::chrono::steady_clock::now() >= *cmd.wall_deadline
                : (cmd.retry_budget -= dt) <= 0.f;
        if (expired) {
            std::string last = cmd.is_consumed() ? cmd.error_message
                                                 : cmd.last_mismatch;
            if (last.empty())
                last = std::format(
                    "'{}' never passed{}", cmd.name,
                    cmd.recognised ? ""
                                   : "; nothing consumed or retried it, is its "
                                     "handler registered on this SystemManager?");
            cmd.fail(std::format("{} {}s: {}",
                                 cmd.wall_deadline ? "wait_until_wall"
                                                   : "wait_until",
                                 cmd.wait_until_seconds, last));
            return true;
        }
        if (cmd.is_consumed()) {
            cmd.rearm();
        } else {
            cmd.frames_alive = 0;
            cmd.reset_retry();
        }
        return false;
    }
};

}  // namespace testing
}  // namespace afterhours

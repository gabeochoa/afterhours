#pragma once

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "../core/base_component.h"
#include "../ecs.h"
#include "../core/entity_query.h"
#include "../core/system.h"
#include "../developer.h"
#include "../drawing_helpers.h"
#include "animation/store.h"
#include "color.h"
#include "notifications.h"
#include "ui/element_result.h"
#include "ui/imm_components.h"
#include "ui/rendering.h"
#include "ui/text_measure.h"
#include "ui/theme.h"
#include "ui/ui_collection.h"
#include "window_manager.h"

namespace afterhours {

struct toast : developer::Plugin {
    enum class Level { Info, Success, Warning, Error, Custom };
    enum class Position { TopLeft, TopRight, BottomLeft, BottomRight, BottomCenter };
    static inline Position position = Position::BottomCenter;

    // Resolution-scaled sizes (designed for 720p, scales proportionally)
    static inline ui::Size WIDTH = ui::h720(340.0f);
    static inline ui::Size HEIGHT = ui::h720(48.0f);
    static inline ui::Size PADDING = ui::h720(14.0f);
    static inline ui::Size TOAST_GAP = ui::h720(8.0f);
    // TODO: let apps configure MAX_VISIBLE like WIDTH/HEIGHT/position
    static inline int MAX_VISIBLE = 3;

    // Opt-in presence motion. The library default is still the lifetime
    // fade every existing caller gets; setting toast::MOTION (app-wide) or
    // Options::motion (one toast) is what turns this on, so a later default
    // flip is its own decision. Durations are the ones already in the
    // library: fade_in's 250ms in, reveal's 200ms out, and the 24px slide
    // the lifetime fade has always used. No source gave swipe numbers, so
    // those two are plain fields rather than constants buried in layout.
    struct Motion {
        float enter_seconds = 0.25f;
        float exit_seconds = 0.20f;
        float slide_px = 24.f;
        float swipe_threshold = 0.35f;      // fraction of the toast's width
        float swipe_velocity_px_s = 600.f;  // a flick counts before the line
    };
    static inline std::optional<Motion> MOTION;

    // Screen pixels: a toast writes its own computed rect, so nothing later
    // in layout will scale it. That is why the mode has to come along --
    // without it an Adaptive toast stayed at its logical size.
    static float resolve_size(const ui::Size &size, int screen_w,
                              int screen_h,
                              ui::ScalingMode mode =
                                  ui::ScalingMode::Proportional,
                              float ui_scale = 1.f) {
        if (size.dim == ui::Dim::Percent)
            return size.value * static_cast<float>(screen_w);
        if (!ui::resolves_without_tree(size.dim))
            return size.value;
        // Height as the dimension keeps the h720() defaults meaning what they
        // always did, on both axes.
        return ui::resolve_to_pixels(size, static_cast<float>(screen_h), mode,
                                     ui_scale, static_cast<float>(screen_h),
                                     static_cast<float>(screen_w));
    }

    // How one toast looks, decided when it is sent. Toasts are not rebuilt
    // every frame, so before this a caller who wanted a wider toast, their
    // own face, or no [!] prefix reached into the returned entity and edited
    // components the layout system also writes -- and the next screen's
    // defaults could still be the ones it measured with. Every field is
    // optional: unset means the level, theme and defaults answer, exactly
    // as they did.
    struct ToastStyle {
        std::optional<Color> background;
        std::optional<Color> text;
        std::optional<Color> border;
        std::optional<std::string> font;
        std::optional<ui::Size> font_size;
        std::optional<ui::Size> width;
        std::optional<float> corner_radius;
        // The text prefix. Unset keeps the level's; an empty string is how
        // a warning stops saying [!].
        std::optional<std::string> icon;
        std::optional<int> render_layer;
        std::optional<std::string> debug_name;
    };

    // Per-toast choices for send(). Duration <= 0 takes the level's usual
    // one; length scaling only ever stretches that floor. Style lives here
    // too, so one call can ask for a styled, pinned, swipeable toast.
    struct Options {
        float duration = 0.f;
        bool pinned = false;          // stays until dismissed or swiped
        bool swipe_dismiss = false;   // implies Motion{} if none is set
        bool length_scaled_duration = false;
        float seconds_per_word = 0.35f;
        std::optional<Motion> motion;
        Color custom_color = {100, 100, 100, 255};
        ToastStyle style;
    };

    // Root container for all toasts - singleton
    struct ToastRoot : BaseComponent {
        EntityID entity_id = -1;
    };

    // Component attached to individual toast entities
    struct Toast : BaseComponent {
        std::string message;
        Level level = Level::Info;
        Color custom_color = {100, 100, 100, 255};
        float duration = 3.0f;
        float elapsed = 0.0f;
        bool dismissed = false;
        bool hovered = false;
        int render_layer = 100;
        // A QueueRenderer entity takes its time from the queue, so the
        // update system leaves it alone rather than ageing it twice.
        bool queue_managed = false;
        bool pinned = false;
        bool swipe_dismiss = false;
        enum struct Phase { Entering, Visible, Exiting, Finished };
        Phase phase = Phase::Visible;
        std::optional<Motion> motion_cfg;
        // Presence is the enter/exit track and only that: dwell time lives
        // in elapsed, so a 3s and a 10s toast leave in the same 200ms
        // instead of the long one fading for most of its life.
        motion::Track<float> presence_track;
        motion::Track<float> slot_track;
        motion::Track<float> swipe_track;
        bool slot_placed = false;
        bool dragging = false;
        float drag_start_x = 0.f;
        float drag_last_x = 0.f;
        float drag_velocity = 0.f;

        Toast() = default;
        Toast(Level lvl, float dur, Color color = {100, 100, 100, 255})
            : level(lvl), custom_color(color), duration(dur) {}

        [[nodiscard]] float progress() const {
            if (pinned) return 1.0f;
            if (duration <= 0.0f) return 0.0f;
            return 1.0f - std::clamp(elapsed / duration, 0.0f, 1.0f);
        }

        // Finished, not merely leaving: an exiting toast still has pixels
        // on screen, still counts against the visible cap, and can be
        // revived by sending the same message again.
        [[nodiscard]] bool is_expired() const {
            if (motion_cfg) return phase == Phase::Finished;
            return dismissed || (!pinned && elapsed >= duration);
        }
        [[nodiscard]] bool is_exiting() const { return phase == Phase::Exiting; }
        [[nodiscard]] float presence() const {
            return presence_track.started()
                       ? std::clamp(presence_track.value(), 0.f, 1.f)
                       : 1.f;
        }

        static motion::Mode fade_mode(float seconds) {
            // Reduced motion keeps the fade and drops the travel (layout
            // zeroes the slide); 150ms is ui_motion's substitute duration.
            if (motion::is_reduced()) seconds = std::min(seconds, 0.15f);
            return motion::ease(std::max(seconds, 0.f),
                                motion::ease_out_strong());
        }
        void begin_enter(bool from_rest = false) {
            if (!motion_cfg) { phase = Phase::Visible; return; }
            presence_track.reduced_fade(true);
            if (motion::is_instant() || motion_cfg->enter_seconds <= 0.f) {
                presence_track.from(1.f);
                phase = Phase::Visible;
                return;
            }
            if (from_rest) presence_track.from(0.f);
            presence_track.to(1.f, fade_mode(motion_cfg->enter_seconds));
            phase = Phase::Entering;
        }
        void begin_exit() {
            if (phase == Phase::Exiting || phase == Phase::Finished) return;
            if (!motion_cfg || motion::is_instant() ||
                motion_cfg->exit_seconds <= 0.f) {
                phase = Phase::Finished;
                return;
            }
            presence_track.reduced_fade(true);
            presence_track.to(0.f, fade_mode(motion_cfg->exit_seconds));
            phase = Phase::Exiting;
        }
        void dismiss() {
            dismissed = true;
            begin_exit();
        }
        void pin(bool on = true) { pinned = on; }

        // Presence only, for a toast whose dwell someone else owns (the
        // notification queue). Exit still finishes here.
        void advance_tracks(float dt) {
            if (phase == Phase::Finished) return;
            presence_track.advance(dt);
            slot_track.advance(dt);
            if (!dragging || is_exiting()) swipe_track.advance(dt);
            if (is_exiting() && !presence_track.active())
                phase = Phase::Finished;
            else if (phase == Phase::Entering && !presence_track.active())
                phase = Phase::Visible;
        }
        void advance(float dt) {
            if (phase == Phase::Finished) return;
            // Hover pauses the dwell, not the arrival: a toast hovered
            // mid-enter should still finish arriving.
            if (!is_exiting() && !hovered && !dragging) elapsed += dt;
            advance_tracks(dt);
            if (!is_exiting() && phase != Phase::Finished && !pinned &&
                elapsed >= duration)
                begin_exit();
        }
    };

    struct detail {
        // Toasts are UI entities, so they live where every other UI entity
        // does, whatever collection happens to be default at the call site.
        // EntityHelper::createEntity() put a toast scheduled from a scoped
        // game collection somewhere no UI pass ever looks, and the render
        // bridge's fallback to the current default only hid that while the
        // toast's collection stayed default. Under
        // AFTER_HOURS_UI_SINGLE_COLLECTION this is the default collection
        // and nothing changes.
        static EntityCollection &collection() {
            return ui::UICollectionHolder::get().collection;
        }

        // init_ui_plugin() registers the context in both collections, but a
        // harness may only register it in one, and the resolution singleton
        // only ever lands in the default. UI first, then default.
        template<typename T> static T *singleton() {
            // has_singleton() first: get_singleton_cmp() warns about a
            // missing singleton, and missing from one of the two maps is
            // the normal case here.
            if (collection().has_singleton<T>())
                return collection().get_singleton_cmp<T>();
            if (EntityHelper::has_singleton<T>())
                return EntityHelper::get_singleton_cmp<T>();
            return nullptr;
        }

        // The toast queries all go through here, and they all merge. A toast
        // scheduled earlier in the frame is still in temp at this point, and
        // a query that misses it stacks a duplicate, ignores the cap, or
        // leaves it unlaid-out until some later pass merges for its own
        // reasons.
        static RefEntities live_and_dead_toasts() {
            return EntityQuery(collection(), {.force_merge = true})
                .whereHasComponent<Toast>()
                .gen();
        }

        [[nodiscard]] static float ease_out_expo(float t) {
            return t >= 1.0f ? 1.0f : 1.0f - std::pow(2.0f, -10.0f * t);
        }

        // Only warnings/errors get a text prefix; info/success stay clean.
        [[nodiscard]] static std::string icon_for_level(Level level) {
            switch (level) {
                case Level::Warning:
                    return "[!]";
                case Level::Error:
                    return "[X]";
                case Level::Success:
                case Level::Custom:
                case Level::Info:
                default:
                    return "";
            }
        }

        static void init_singleton(Entity &singleton) {
            Entity &root_entity = collection().createEntity();
            root_entity.addComponent<ui::UIComponent>(root_entity.id);
            root_entity.get<ui::UIComponent>().make_absolute();

            singleton.addComponent<ToastRoot>();
            singleton.get<ToastRoot>().entity_id = root_entity.id;
            register_root_singleton(singleton);
        }

        // Both maps, the way init_ui_plugin() registers its own singletons:
        // a call made while some other collection is scoped default still
        // has to be findable afterwards, and one made from a harness that
        // only ever looks in the default has to work too.
        static void register_root_singleton(Entity &singleton) {
            if (!collection().has_singleton<ToastRoot>())
                collection().registerSingleton<ToastRoot>(singleton);
            if (!EntityHelper::has_singleton<ToastRoot>())
                EntityHelper::registerSingleton<ToastRoot>(singleton);
        }

        static float wrapped_height(const std::string &text, float width_px,
                                    float min_height, const std::string &font,
                                    float font_px, float inset_x,
                                    float inset_y) {
            if (text.empty() || width_px <= 2.f * inset_x || font_px <= 0.f)
                return min_height;
            const auto m = ui::measure_text_wrapped(
                text, width_px - 2.f * inset_x, font, font_px);
            if (m.line_count <= 1) return min_height;
            return std::max(min_height,
                            m.height + 2.f * inset_y + inset_x);
        }

        static void apply_style(ui::imm::HasUIContext auto &ctx, Entity &entity,
                                const ToastStyle &style) {
            using namespace ui;
            auto &cmp = entity.get<UIComponent>();
            if (style.background) {
                entity.get<HasColor>().fetch_fn = nullptr;
                entity.get<HasColor>().set(*style.background);
                entity.get<Toast>().custom_color = *style.background;
                // Text was contrasted against the level colour; a new fill
                // without a new ink gets contrasted again.
                if (!style.text && entity.has<HasLabel>())
                    entity.get<HasLabel>().explicit_text_color =
                        colors::auto_text_color(*style.background, ctx.theme.font,
                                                ctx.theme.darkfont);
            }
            if (style.text && entity.has<HasLabel>())
                entity.get<HasLabel>().explicit_text_color = *style.text;
            if (style.border) {
                auto &border = entity.addComponentIfMissing<HasBorder>();
                border.border = Border::all(*style.border, pixels(1.f));
            }
            if (style.font || style.font_size)
                cmp.enable_font(style.font.value_or(cmp.font_name),
                                style.font_size.value_or(cmp.font_size), true);
            if (style.width)
                cmp.set_desired_width(*style.width);
            if (style.corner_radius && entity.has<HasRoundedCorners>())
                entity.get<HasRoundedCorners>().set_radius_px(
                    *style.corner_radius);
            if (style.render_layer)
                entity.get<Toast>().render_layer = *style.render_layer;
            if (style.debug_name && entity.has<UIComponentDebug>())
                entity.get<UIComponentDebug>().name_value = *style.debug_name;
        }
        static float duration_for(const std::string &msg, float floor,
                                  const Options &opts) {
            if (!opts.length_scaled_duration) return floor;
            int words = 0;
            bool in_word = false;
            for (unsigned char c : msg) {
                const bool space = c == ' ' || c == '\t' || c == '\n';
                if (!space && !in_word) words++;
                in_word = !space;
            }
            return std::max(floor, float(words) *
                                       std::max(opts.seconds_per_word, 0.f));
        }
        static void apply_options(Toast &t, const Options &opts) {
            t.pinned = t.pinned || opts.pinned;
            t.swipe_dismiss = t.swipe_dismiss || opts.swipe_dismiss;
            if (opts.motion) t.motion_cfg = opts.motion;
            // A swipe that vanishes on release is not a swipe.
            if (t.swipe_dismiss && !t.motion_cfg) t.motion_cfg = Motion{};
        }

        static ui::imm::ElementResult create_simple_toast(
            ui::imm::HasUIContext auto &ctx, const std::string &msg,
            Level level, float duration,
            Color custom_color, Options opts) {
            const ToastStyle &style = opts.style;
            if (style.background) custom_color = *style.background;
            // Set the label with icon and message (no prefix for info/success).
            std::string icon = style.icon.value_or(icon_for_level(level));
            const std::string label =
                icon.empty() ? msg : icon + " " + msg;
            duration = duration_for(msg, duration, opts);

            for (Entity &entity : live_and_dead_toasts()) {
                Toast &existing = entity.get<Toast>();
                if (!entity.cleanup && !existing.queue_managed &&
                    !existing.is_expired() &&
                    existing.level == level && existing.message == label &&
                    (level != Level::Custom ||
                     (existing.custom_color.r == custom_color.r && existing.custom_color.g == custom_color.g &&
                      existing.custom_color.b == custom_color.b && existing.custom_color.a == custom_color.a))) {
                    existing.elapsed = 0.f;
                    existing.duration = duration;
                    // The same toast sent again in new clothes wears them:
                    // dedupe is about not stacking duplicates, not about
                    // ignoring the second call.
                    apply_style(ctx, entity, style);
                    existing.dismissed = false;
                    apply_options(existing, opts);
                    // Sending it again mid-exit brings it back from where
                    // the fade had got to, rather than restarting it.
                    if (existing.is_exiting()) {
                        existing.begin_enter();
                        existing.swipe_track.to(0.f, motion::Spring::move());
                    }
                    return {true, entity};
                }
            }

            ui::imm::ElementResult result =
                schedule(ctx, level, duration, custom_color, style);
            result.ent().get<ui::HasLabel>().label = label;
            Toast &t = result.ent().get<Toast>();
            t.message = label;
            if (opts.motion || opts.swipe_dismiss || opts.pinned) {
                apply_options(t, opts);
                t.begin_enter(true);
            }
            return result;
        }
    };

    // Get the toast root entity (for custom toast composition)
    static Entity &get_root() {
        auto *root = detail::singleton<ToastRoot>();
        if (root && root->entity_id >= 0) {
            auto opt =
                ui::UICollectionHolder::getEntityForID(root->entity_id);
            if (opt.has_value()) {
                return opt.asE();
            }
        }
        throw std::runtime_error(
            "Toast root not initialized. Call "
            "toast::add_singleton_components() first.");
    }

    // Create a toast as an independent entity (not part of IMM lifecycle)
    // Returns ElementResult where result is true when toast is visible
    // Note: Toasts are created once and managed by ToastUpdateSystem, they
    // don't follow the IMM pattern of being recreated every frame.
    static ui::imm::ElementResult schedule(
        ui::imm::HasUIContext auto &ctx, Level level = Level::Info,
        float duration = 3.0f, Color custom_color = {100, 100, 100, 255},
        const ToastStyle &style = ToastStyle{},
        bool queue_managed = false) {
        using namespace ui;

        if (!queue_managed) {
            // The cap is for direct toasts. A notification queue owns its
            // own visible count, and a pinned toast stays until somebody
            // dismisses it, so neither is this eviction's to take.
            RefEntities live;
            for (Entity &e : detail::live_and_dead_toasts()) {
                const Toast &t = e.get<Toast>();
                if (!e.cleanup && !t.queue_managed && !t.pinned &&
                    !t.is_expired())
                    live.emplace_back(e);
            }
            std::sort(live.begin(), live.end(),
                      [](Entity &a, Entity &b) {
                          return a.get<Toast>().elapsed >
                                 b.get<Toast>().elapsed;
                      });
            while (static_cast<int>(live.size()) >= MAX_VISIBLE) {
                live.front().get().cleanup = true;
                live.erase(live.begin());
            }
        }

        // Create independent entity (not through IMM mk()). No imm record,
        // so retire_unbuilt_ui_elements() leaves it alone and the toast
        // update owns its lifetime.
        Entity &entity = detail::collection().createEntity();

        // Determine background color
        Color bg_color = [&]() {
            if (level == Level::Custom) {
                return custom_color;
            }
            switch (level) {
                case Level::Success:
                    return ctx.theme.success;
                case Level::Warning:
                    return ctx.theme.warning;
                case Level::Error:
                    return ctx.theme.error;
                case Level::Custom:
                case Level::Info:
                default:
                    return ctx.theme.primary;
            }
        }();

        // Add UI component manually (not through IMM)
        entity.addComponent<UIComponent>(entity.id);
        auto &ui = entity.get<UIComponent>();
        ui.make_absolute();
        ui.set_desired_width(WIDTH).set_desired_height(HEIGHT);
        ui.flex_direction = FlexDirection::Row;
        const auto &defaults = imm::UIStylingDefaults::get();
        const auto &font_name = defaults.resolved_font_name();
        ui.enable_font(font_name, defaults.default_font_size, true);
        ui.resolved_scaling_mode = ctx.scaling_mode.value_or(defaults.scaling_mode);

        // Get screen resolution to resolve sizes
        auto *res = detail::singleton<
            window_manager::ProvidesCurrentResolution>();
        if (res) {
            int screen_w = res->current_resolution.width;
            int screen_h = res->current_resolution.height;
            ui.computed[Axis::X] = resolve_size(WIDTH, screen_w, screen_h,
                                                ui.resolved_scaling_mode,
                                                ctx.theme.ui_scale);
            ui.computed[Axis::Y] = resolve_size(HEIGHT, screen_w, screen_h,
                                                ui.resolved_scaling_mode,
                                                ctx.theme.ui_scale);
        }

        entity.addComponent<HasColor>(bg_color);
        entity.addComponent<ui::HasOpacity>(1.0f);
        entity.addComponent<ui::HasRoundedCorners>()
            .set(ctx.theme.rounded_corners)
            .set_roundness(ctx.theme.roundness)
            .set_radius_px(ctx.theme.corner_radius)
            .set_corner_curve(ctx.theme.corner_curve);
        entity.addComponent<Toast>(Toast(level, duration, bg_color));
        auto &label = entity.addComponent<ui::HasLabel>("");
        label.text_overflow = ui::TextOverflow::Wrap;
        label.text_inset = Vector2Type{12.f, 8.f};
        label.explicit_text_color =
            colors::auto_text_color(bg_color, ctx.theme.font, ctx.theme.darkfont);
        entity.addComponent<ui::UIComponentDebug>("toast");
        detail::apply_style(ctx, entity, style);

        // Note: Don't queue for render here - ToastLayoutSystem handles
        // rendering after positioning to avoid flash at (0,0)

        // Toast is visible when not expired
        Toast &t = entity.get<Toast>();
        t.queue_managed = queue_managed;
        t.motion_cfg = MOTION;
        t.begin_enter(true);
        bool is_visible = !t.is_expired();

        return {is_visible, entity};
    }

    static ui::imm::ElementResult send_info(ui::imm::HasUIContext auto &ctx,
                                            const std::string &msg,
                                            float duration = 3.0f, const ToastStyle &style = ToastStyle{}) {
        return detail::create_simple_toast(ctx, msg, Level::Info, duration, {100, 100, 100, 255}, Options{.style = style});
    }

    static ui::imm::ElementResult send_success(ui::imm::HasUIContext auto &ctx,
                                               const std::string &msg,
                                               float duration = 3.0f, const ToastStyle &style = ToastStyle{}) {
        return detail::create_simple_toast(ctx, msg, Level::Success, duration, {100, 100, 100, 255}, Options{.style = style});
    }

    static ui::imm::ElementResult send_warning(ui::imm::HasUIContext auto &ctx,
                                               const std::string &msg,
                                               float duration = 5.0f, const ToastStyle &style = ToastStyle{}) {
        return detail::create_simple_toast(ctx, msg, Level::Warning, duration, {100, 100, 100, 255}, Options{.style = style});
    }

    static ui::imm::ElementResult send_error(ui::imm::HasUIContext auto &ctx,
                                             const std::string &msg,
                                             float duration = 7.0f, const ToastStyle &style = ToastStyle{}) {
        return detail::create_simple_toast(ctx, msg, Level::Error, duration, {100, 100, 100, 255}, Options{.style = style});
    }

    static ui::imm::ElementResult send_custom(ui::imm::HasUIContext auto &ctx,
                                              const std::string &msg,
                                              Color color,
                                              float duration = 3.0f,
                                              const ToastStyle &style = ToastStyle{}) {
        return detail::create_simple_toast(ctx, msg, Level::Custom, duration,
                                           color, Options{.style = style});
    }

    // One toast with its own choices: styled, pinned, swipeable, longer for
    // a longer message, or carrying motion while the rest of the app has not
    // opted in yet.
    static ui::imm::ElementResult send(ui::imm::HasUIContext auto &ctx,
                                       Level level, const std::string &msg,
                                       Options opts) {
        const float usual = level == Level::Warning ? 5.f
                            : level == Level::Error ? 7.f
                                                    : 3.f;
        return detail::create_simple_toast(
            ctx, msg, level, opts.duration > 0.f ? opts.duration : usual,
            opts.style.background.value_or(opts.custom_color), opts);
    }

    static ui::imm::ElementResult send(ui::imm::HasUIContext auto &ctx,
                                       Level level, const std::string &msg) {
        return send(ctx, level, msg, Options{});
    }

    static ui::imm::ElementResult send(ui::imm::HasUIContext auto &ctx,
                                       const std::string &msg,
                                       Level level = Level::Info,
                                       float duration = 3.0f,
                                       const ToastStyle &style = ToastStyle{}) {
        return detail::create_simple_toast(
            ctx, msg, level, duration,
            style.background.value_or(Color{100, 100, 100, 255}),
            Options{.style = style});
    }

    // The UI plugin as one renderer of notifications::Queue, beside the raw
    // draw_queue and whatever panel a game designs for itself. The queue
    // owns identity, priority, replacement, dwell, expiry and how many are
    // visible; this renderer owns only how those items look and move, so
    // its style and motion are the toast plugin's own rather than a second
    // notification system. sync() makes the entities match the visible
    // items: a replacement keeps its entity, an item that leaves plays its
    // exit before cleanup (and revives that entity if it returns mid-exit),
    // and hover/click go back the other way as pause/dismiss. Call it after
    // queue.update(dt) each frame.
    //
    // schedule() creates these in the UI collection, so this renderer
    // resolves its entities there too.
    struct QueueRenderer {
        Level level = Level::Info;
        ToastStyle style;
        // Unset takes the app-wide MOTION, if any.
        std::optional<Motion> motion;
        bool swipe_dismiss = false;

        void sync(ui::imm::HasUIContext auto &ctx, notifications::Queue &queue) {
            // Report last frame's hover and click before reading the queue,
            // so a dismissed item doesn't stay visible for one extra frame.
            // An exiting item takes no input, so it reports nothing.
            for (auto &[id, entity_id] : entities) {
                auto opt = ui::UICollectionHolder::getEntityForID(entity_id);
                if (!opt.has_value() || !opt.asE().has<Toast>()) continue;
                const Toast &t = opt.asE().get<Toast>();
                if (t.dismissed) queue.dismiss(id);
                else if (!t.is_exiting()) queue.set_paused(id, t.hovered);
            }
            const auto visible = queue.visible();
            for (auto it = entities.begin(); it != entities.end();) {
                auto opt = ui::UICollectionHolder::getEntityForID(it->second);
                if (!opt.has_value() || !opt.asE().has<Toast>()) {
                    it = entities.erase(it);
                    continue;
                }
                Toast &t = opt.asE().get<Toast>();
                const bool on_screen = std::any_of(
                    visible.begin(), visible.end(),
                    [&](const notifications::Item *i) { return i->id == it->first; });
                if (on_screen && t.phase != Toast::Phase::Finished) {
                    ++it;
                    continue;
                }
                if (!on_screen && t.motion_cfg &&
                    t.phase != Toast::Phase::Finished) {
                    // Displaced, expired or dismissed: the queue has spoken,
                    // and the exit is the renderer's to finish.
                    t.begin_exit();
                    if (t.phase != Toast::Phase::Finished) { ++it; continue; }
                }
                opt.asE().cleanup = true;
                it = entities.erase(it);
            }
            for (const notifications::Item *item : visible) {
                Entity *entity = nullptr;
                if (const auto it = entities.find(item->id); it != entities.end()) {
                    if (auto opt = ui::UICollectionHolder::getEntityForID(it->second);
                        opt.has_value() && !opt.asE().cleanup)
                        entity = &opt.asE();
                }
                if (!entity) {
                    // A permanent item gets a duration the layout's fade can't
                    // reach; the queue decides when it leaves.
                    auto result = schedule(
                        ctx, level,
                        item->permanent() ? 3600.0f : item->notice.duration,
                        style.background.value_or(Color{100, 100, 100, 255}),
                        style, true);
                    entity = &result.ent();
                    Toast &t = entity->get<Toast>();
                    t.swipe_dismiss = swipe_dismiss;
                    if (motion || swipe_dismiss) {
                        t.motion_cfg = motion.value_or(
                            t.motion_cfg.value_or(Motion{}));
                        t.begin_enter(true);
                    }
                    entities[item->id] = entity->id;
                }
                std::string label = item->sender();
                bool first_line = true;
                for (const std::string &line : item->lines()) {
                    if (!label.empty()) label += first_line ? ": " : " ";
                    label += line;
                    first_line = false;
                }
                if (style.icon && !style.icon->empty())
                    label = *style.icon + " " + label;
                Toast &t = entity->get<Toast>();
                if (t.is_exiting()) {
                    t.begin_enter();
                    t.swipe_track.to(0.f, motion::Spring::move());
                }
                t.message = label;
                t.duration = item->permanent() ? 3600.0f : item->notice.duration;
                t.pinned = item->permanent();
                t.elapsed = item->elapsed;
                t.dismissed = false;
                if (entity->has<ui::HasLabel>())
                    entity->get<ui::HasLabel>().label = label;
            }
        }

        // For tests and for a game that wants to decorate an item's entity.
        // An item mid-exit still answers here until its fade finishes.
        [[nodiscard]] std::optional<EntityID> entity_for(notifications::Id id) const {
            const auto it = entities.find(id);
            return it == entities.end() ? std::nullopt
                                         : std::optional<EntityID>{it->second};
        }

    private:
        std::map<notifications::Id, EntityID> entities;
    };

    struct ToastUpdateSystem : System<Toast> {
        // The manager this sits in iterates the default collection, which
        // holds no toasts, so the per-entity pass would never see one. It
        // queries the UI collection itself instead; for_each_with() below
        // stays the unit of work, and callers may still drive it by hand.
        bool should_iterate() const override { return false; }
        void once(float dt) override {
            for (Entity &entity : detail::live_and_dead_toasts())
                if (!entity.cleanup)
                    for_each_with(entity, entity.get<Toast>(), dt);
        }
        void for_each_with(Entity &entity, Toast &t, float dt) override {
            // Motion time, not raw time: pausing the game used to leave
            // toasts expiring behind the pause menu, and time_scale moved
            // every track except this one. scaled_dt's hitch ceiling comes
            // with it, so a debugger stop does not clear the stack either.
            // A queue item's dwell belongs to the queue; only its presence
            // tracks run here, or it would age twice and never arrive.
            if (t.queue_managed) {
                t.advance_tracks(motion::scaled_dt(dt));
                if (t.phase == Toast::Phase::Finished) entity.cleanup = true;
                return;
            }
            t.advance(motion::scaled_dt(dt));
            if (t.is_expired()) entity.cleanup = true;
        }
    };

    template<typename InputAction>
    struct ToastLayoutSystem : System<> {
        bool should_iterate() const override { return false; }
        void once(float dt) override {
            auto *res = detail::singleton<
                window_manager::ProvidesCurrentResolution>();
            if (!res) return;

            int screen_w = res->current_resolution.width;
            int screen_h = res->current_resolution.height;

            auto *ctx_ptr = detail::singleton<ui::UIContext<InputAction>>();
            const ui::ScalingMode scaling =
                ctx_ptr ? ctx_ptr->scaling_mode.value_or(
                              ui::imm::UIStylingDefaults::get().scaling_mode)
                        : ui::imm::UIStylingDefaults::get().scaling_mode;
            const float ui_scale =
                ctx_ptr ? ctx_ptr->theme.ui_scale
                        : ui::imm::ThemeDefaults::get().theme.ui_scale;

            // Resolve sizes for current resolution
            float width_px = resolve_size(WIDTH, screen_w, screen_h, scaling, ui_scale);
            float height_px = resolve_size(HEIGHT, screen_w, screen_h, scaling, ui_scale);
            float padding_px = resolve_size(PADDING, screen_w, screen_h, scaling, ui_scale);
            float gap_px = resolve_size(TOAST_GAP, screen_w, screen_h, scaling, ui_scale);
            float y_offset = 0.f;
            int index = 0;

            for (Entity &entity : detail::live_and_dead_toasts()) {
                if (!entity.has<ui::UIComponent>()) continue;
                Toast &t = entity.get<Toast>();
                ui::UIComponent &ui = entity.get<ui::UIComponent>();

                if (ui.desired[ui::Axis::X].dim != ui::Dim::None)
                    ui.computed[ui::Axis::X] = resolve_size(ui.desired[ui::Axis::X], screen_w, screen_h, ui.resolved_scaling_mode, ui_scale);
                else if (ui.computed[ui::Axis::X] <= 0)
                    ui.computed[ui::Axis::X] = width_px;
                float base_height = height_px;
                if (ui.desired[ui::Axis::Y].dim != ui::Dim::None)
                    base_height = resolve_size(ui.desired[ui::Axis::Y], screen_w, screen_h, ui.resolved_scaling_mode, ui_scale);

                float toast_height = base_height;
                if (entity.has<ui::HasLabel>()) {
                    const auto &label = entity.get<ui::HasLabel>();
                    const Vector2Type inset =
                        label.text_inset.value_or(Vector2Type{12.f, 8.f});
                    toast_height = detail::wrapped_height(
                        label.label, ui.computed[ui::Axis::X], base_height,
                        ui.resolved_font_name(),
                        resolve_size(ui.font_size, screen_w, screen_h, ui.resolved_scaling_mode, ui_scale),
                        inset.x, inset.y);
                    toast_height = std::min(
                        toast_height,
                        std::max(base_height,
                                 static_cast<float>(screen_h) - 2.f * padding_px));
                }
                ui.computed[ui::Axis::Y] = toast_height;
                float y_pos = static_cast<float>(screen_h) - padding_px -
                              toast_height - y_offset;
                const bool at_top = position == Position::TopLeft || position == Position::TopRight;
                if (at_top) y_pos = padding_px + y_offset;
                const float toast_width = ui.computed[ui::Axis::X];
                float x_pos = (static_cast<float>(screen_w) - toast_width) / 2.0f;
                if (position == Position::TopLeft || position == Position::BottomLeft)
                    x_pos = padding_px;
                if (position == Position::TopRight || position == Position::BottomRight)
                    x_pos = static_cast<float>(screen_w) - padding_px - toast_width;

                const bool instant = motion::is_instant();
                // A slot is a target, not an assignment. An exiting toast
                // gives its slot up at once and keeps the y it had, so the
                // ones above it glide into the gap while it fades rather
                // than waiting for it to vanish and then jumping.
                if (t.motion_cfg) {
                    if (!t.slot_placed) {
                        t.slot_track.from(y_pos);
                        t.swipe_track.from(0.f);
                        t.slot_placed = true;
                    } else if (!t.is_exiting() &&
                               std::fabs(t.slot_track.target() - y_pos) > 0.5f) {
                        t.slot_track.to(y_pos, motion::Spring::move());
                    }
                    y_pos = (instant || motion::is_reduced()) && !t.is_exiting()
                                ? y_pos
                                : t.slot_track.value();
                }
                if (!t.is_expired() && !t.is_exiting())
                    y_offset += toast_height + gap_px;

                float alpha_ease =
                    t.motion_cfg ? t.presence()
                    : instant    ? 1.0f
                                 : detail::ease_out_expo(t.progress());
                const float slide_px = t.motion_cfg ? t.motion_cfg->slide_px
                                                    : 24.0f;
                float slide_offset =
                    instant || (t.motion_cfg && motion::is_reduced())
                        ? 0.0f
                        : (1.0f - alpha_ease) * slide_px;
                y_pos += at_top ? -slide_offset : slide_offset;

                t.hovered = false;
                if (ctx_ptr && !t.is_expired() && !t.is_exiting()) {
                    const auto &mouse = ctx_ptr->mouse;
                    const float shown_x = x_pos + t.swipe_track.value_or(0.f);
                    const RectangleType rect{shown_x, y_pos, toast_width,
                                             toast_height};
                    t.hovered = ui::is_mouse_inside(mouse.pos, rect);
                    if (t.swipe_dismiss && !t.is_exiting()) {
                        // The press cannot dismiss here: it might be the
                        // start of a swipe. A press that goes nowhere still
                        // counts as the click it always was, on release.
                        if (t.hovered && mouse.just_pressed) {
                            t.dragging = true;
                            t.drag_start_x = mouse.pos.x;
                            t.drag_last_x = mouse.pos.x;
                            t.drag_velocity = 0.f;
                            t.swipe_track.from(0.f);
                        } else if (t.dragging && mouse.left_down) {
                            if (dt > 0.f)
                                t.drag_velocity =
                                    (mouse.pos.x - t.drag_last_x) / dt;
                            t.drag_last_x = mouse.pos.x;
                            t.swipe_track.from(mouse.pos.x - t.drag_start_x);
                        }
                        if (t.dragging && mouse.just_released) {
                            t.dragging = false;
                            const float off = t.swipe_track.value();
                            const float line = std::max(
                                t.motion_cfg->swipe_threshold, 0.f) * toast_width;
                            const bool flicked =
                                std::fabs(t.drag_velocity) >=
                                    t.motion_cfg->swipe_velocity_px_s &&
                                ((off > 0.f) == (t.drag_velocity > 0.f)) &&
                                std::fabs(off) > 6.f;
                            if (std::fabs(off) >= line || flicked) {
                                const float way = off < 0.f ? -1.f : 1.f;
                                t.swipe_track.to(
                                    way * (toast_width + padding_px),
                                    Toast::fade_mode(
                                        t.motion_cfg->exit_seconds));
                                t.dismiss();
                            } else if (std::fabs(off) <= 6.f) {
                                t.dismiss();
                            } else {
                                t.swipe_track.to(0.f, motion::Spring::move());
                            }
                        }
                        if (t.dragging) t.hovered = true;
                    } else if (t.hovered && mouse.just_pressed) {
                        t.dismiss();
                    }
                }
                // Direct manipulation follows the hand even under reduced
                // motion; everything the library moves on its own does not.
                if (t.motion_cfg &&
                    (!motion::is_reduced() || t.dragging))
                    x_pos += t.swipe_track.value_or(0.f);

                ui.computed_rel[ui::Axis::X] = x_pos;
                ui.computed_rel[ui::Axis::Y] = y_pos;
                if (entity.has<ui::HasOpacity>())
                    entity.get<ui::HasOpacity>().value = alpha_ease;

                if (!t.is_expired() && !entity.cleanup) {
                    if (ctx_ptr) {
                        ctx_ptr->queue_render(ui::RenderInfo{entity.id, t.render_layer});
                    }
                    index++;
                }
            }
        }
    };

    static void add_singleton_components(Entity &singleton) {
        detail::init_singleton(singleton);
    }

    static void enforce_singletons(SystemManager &) {
        // Create singleton immediately if it doesn't exist. In the UI
        // collection, so a scoped game collection at this call can't walk
        // off with it.
        if (detail::singleton<ToastRoot>()) return;
        Entity &singleton = detail::collection().createPermanentEntity();
        detail::init_singleton(singleton);
    }

    static void register_update_systems(SystemManager &sm) {
        sm.register_update_system(std::make_unique<ToastUpdateSystem>());
    }

    // PreRender, not Render. Layout queues render commands, so it has to
    // run before UIPluginRenderBridge flushes them, and a stage says that
    // out loud where registration order only implied it. In the render
    // stage, calling this after ui::register_render_systems() queued every
    // toast one frame too late and BeginUIContextManager cleared the queue
    // before anything read it. ToastPlugin always did it this way.
    template<typename InputAction>
    static void register_layout_systems(SystemManager &sm) {
        sm.register_system(
            Stage::PreRender,
            std::make_unique<ToastLayoutSystem<InputAction>>());
    }
};

template <typename InputAction> struct ToastPlugin {
    void install(PluginContext &ctx) const {
        auto &root = ctx.ensure_singleton<toast::ToastRoot>();
        // ctx.collection may be somebody's game collection. The root is a UI
        // entity like the toasts it stands for, and the singleton has to be
        // reachable from the UI side as well as from wherever the plugin was
        // installed.
        toast::detail::register_root_singleton(
            ctx.collection.get_singleton<toast::ToastRoot>().get());
        if (root.entity_id < 0) {
            auto &ui_coll = toast::detail::collection();
            Entity &root_entity = ui_coll.createEntity();
            root_entity.addComponent<ui::UIComponent>(root_entity.id);
            root_entity.get<ui::UIComponent>().make_absolute();
            root.entity_id = root_entity.id;
            ui_coll.merge_entity_arrays();
        }
        ctx.add_system(Stage::Update,
                       std::make_unique<toast::ToastUpdateSystem>());
        ctx.add_system(Stage::PreRender,
                       std::make_unique<toast::ToastLayoutSystem<InputAction>>());
    }
};

// Compile-time verification that toast satisfies the PluginCore concept
static_assert(developer::PluginCore<toast>,
              "toast must implement the core plugin interface");

}  // namespace afterhours

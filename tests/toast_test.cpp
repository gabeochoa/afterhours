#include "ui_test_harness.h"

#include <afterhours/src/plugins/toast.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

TEST(toast_inherits_font_defaults_and_retains_them_across_screens) {
  ui_test::ImmTestHarness h;
  auto &defaults = UIStylingDefaults::get();
  const auto saved_name = defaults.default_font_name;
  const auto saved_size = defaults.default_font_size;
  defaults.set_default_font("NotificationFont", h720(18));
  h.context().scaling_mode = ScalingMode::Adaptive;
  auto notice = toast::send_info(h.context(), "Saved");
  defaults.set_default_font("NextScreenFont", pixels(24));
  CHECK(notice.cmp().font_name == "NotificationFont");
  CHECK(notice.cmp().font_size.dim == Dim::ScreenPercent);
  CHECK_APPROX(notice.cmp().font_size.value * 720.f, 18.f);
  CHECK(notice.cmp().font_size_explicitly_set);
  CHECK(notice.cmp().resolved_scaling_mode == ScalingMode::Adaptive);
  defaults.set_default_font(saved_name, saved_size);
}

TEST(toast_has_a_font_when_no_app_default_is_configured) {
  ui_test::ImmTestHarness h;
  auto &defaults = UIStylingDefaults::get();
  const auto saved_name = defaults.default_font_name;
  const auto saved_size = defaults.default_font_size;
  defaults.set_default_font(UIComponent::UNSET_FONT, pixels(16));
  auto notice = toast::send_info(h.context(), "Ready");
  CHECK(notice.cmp().font_name == UIComponent::DEFAULT_FONT);
  CHECK_APPROX(notice.cmp().font_size.value, 16.f);
  defaults.set_default_font(saved_name, saved_size);
}

TEST(toast_text_contrasts_with_its_background_after_theme_changes) {
  ui_test::ImmTestHarness h;
  h.context().theme.font = Color{255, 255, 255, 255};
  h.context().theme.darkfont = Color{30, 30, 30, 255};
  for (Color background : {Color{255, 127, 80, 255},
                           Color{16, 24, 32, 255}}) {
    auto notice = toast::send_custom(h.context(), "Notification", background);
    auto next_theme = h.context().theme;
    next_theme.font = next_theme.darkfont = background;
    const auto foreground = ui::detail::resolve_label_color(
        notice.ent().get<HasLabel>(), next_theme);
    CHECK(colors::contrast_ratio(foreground, background) >= 4.5f);
  }
}

TEST(scheduled_toast_fades_over_its_lifetime) {
  ui_test::ImmTestHarness h;
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  auto notice =
      toast::schedule(h.context(), toast::Level::Info, 2.0f);
  h.coll.merge_entity_arrays();
  CHECK(notice.ent().has<HasOpacity>());
  if (notice.ent().has<HasOpacity>()) {
    CHECK(std::fabs(notice.ent().get<HasOpacity>().value - 1.0f) < 0.001f);
    toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
    toast::ToastUpdateSystem update;
    layout.once(0.f);
    CHECK(std::fabs(notice.ent().get<HasOpacity>().value - 1.0f) < 0.001f);
    // In frame-sized steps: scaled_dt's hitch ceiling is part of the
    // behaviour now, and one 1s step is a debugger stop, not a frame.
    for (int i = 0; i < 10; i++)
      update.for_each_with(notice.ent(), notice.ent().get<toast::Toast>(),
                           0.1f);
    layout.once(0.f);
    CHECK(std::fabs(notice.ent().get<HasOpacity>().value - 0.96875f) <
          0.001f);
    for (int i = 0; i < 9; i++)
      update.for_each_with(notice.ent(), notice.ent().get<toast::Toast>(),
                           0.1f);
    layout.once(0.f);
    CHECK(std::fabs(notice.ent().get<HasOpacity>().value -
                    (1.0f - std::pow(2.0f, -0.5f))) < 0.001f);
    update.for_each_with(notice.ent(), notice.ent().get<toast::Toast>(),
                         0.1f);
    layout.once(0.f);
    CHECK(std::fabs(notice.ent().get<HasOpacity>().value) < 0.001f);
  }
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

TEST(toast_snaps_under_instant_mode) {
  ui_test::ImmTestHarness h;
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(h.context_entity());
  auto notice = toast::schedule(h.context(), toast::Level::Info, 2.0f);
  h.coll.merge_entity_arrays();
  toast::ToastUpdateSystem update;
  update.for_each_with(notice.ent(), notice.ent().get<toast::Toast>(), 1.0f);
  motion::set_instant(true);
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(0.f);
  motion::set_instant(false);
  CHECK(notice.ent().has<HasOpacity>());
  if (notice.ent().has<HasOpacity>())
    CHECK(std::fabs(notice.ent().get<HasOpacity>().value - 1.0f) < 0.001f);
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

namespace {
int live_toast_count() {
  int n = 0;
  // Toasts live with the rest of the UI, not in the default collection.
  for (Entity &e : EntityQuery(UICollectionHolder::get().collection,
                               {.force_merge = true})
                       .whereHasComponent<toast::Toast>()
                       .gen())
    if (!e.cleanup && !e.get<toast::Toast>().is_expired()) n++;
  return n;
}

struct CtxSingleton {
  ui_test::ImmTestHarness &h;
  explicit CtxSingleton(ui_test::ImmTestHarness &harness) : h(harness) {
    EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
        h.context_entity());
  }
  ~CtxSingleton() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<ui_test::TestInputAction>>());
  }
};

struct ToastMotionGuard {
  explicit ToastMotionGuard() { toast::MOTION = toast::Motion{}; }
  ~ToastMotionGuard() {
    toast::MOTION.reset();
    motion::pause(false);
    motion::set_time_scale(1.f);
    motion::set_reduced(false);
    motion::set_instant(false);
  }
};
// Fixed 60Hz steps through the real update system, the way a frame loop
// would deliver them.
void step_toast(Entity &e, float seconds) {
  toast::ToastUpdateSystem update;
  for (float done = 0.f; done < seconds - 1e-6f;) {
    const float dt = std::min(1.f / 60.f, seconds - done);
    update.for_each_with(e, e.get<toast::Toast>(), dt);
    done += dt;
  }
}
}

TEST(long_toast_wraps_within_width_and_grows_short_unchanged) {
  ui_test::ImmTestHarness h;
  CtxSingleton guard(h);
  const std::string long_msg =
      "The warehouse upload finished but three photos could not be "
      "matched to a room and need a person to review them today";
  auto notice = toast::send_info(h.context(), long_msg, 30.f);
  auto shorty = toast::send_info(h.context(), "Saved", 30.f);
  h.coll.merge_entity_arrays();
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(0.f);
  CHECK(notice.ent().get<HasLabel>().text_overflow == TextOverflow::Wrap);
  const float base_h = toast::resolve_size(toast::HEIGHT, 800, 600);
  const float width = notice.cmp().rect().width;
  CHECK_APPROX(width, toast::resolve_size(toast::WIDTH, 800, 600));
  CHECK(notice.cmp().rect().height > base_h + 1.f);
  CHECK_APPROX(shorty.cmp().rect().height, base_h);
  const float font_px =
      toast::resolve_size(notice.cmp().font_size, 800, 600);
  const auto lines = wrap_text(notice.ent().get<HasLabel>().label,
                               width - 24.f,
                               notice.cmp().resolved_font_name(), font_px);
  CHECK(lines.size() >= 2);
  for (const auto &line : lines)
    CHECK(measure_text_line(line, notice.cmp().resolved_font_name(),
                            font_px)
              .x <=
          width - 24.f + 0.5f);
}

TEST(duplicate_toast_merges_and_refreshes_instead_of_stacking) {
  ui_test::ImmTestHarness h;
  auto first = toast::send_info(h.context(), "Synced", 30.f);
  h.coll.merge_entity_arrays();
  first.ent().get<toast::Toast>().elapsed = 2.f;
  const int before = live_toast_count();
  auto again = toast::send_info(h.context(), "Synced", 30.f);
  h.coll.merge_entity_arrays();
  CHECK(again.ent().id == first.ent().id);
  CHECK(live_toast_count() == before);
  CHECK_APPROX(first.ent().get<toast::Toast>().elapsed, 0.f);
}

TEST(toast_stack_is_capped_at_max_visible) {
  ui_test::ImmTestHarness h;
  for (int i = 0; i < toast::MAX_VISIBLE + 2; i++) {
    toast::send_info(h.context(), "Notice " + std::to_string(i), 30.f);
    h.coll.merge_entity_arrays();
  }
  CHECK(live_toast_count() == toast::MAX_VISIBLE);
}

TEST(hover_pauses_expiry_and_click_dismisses) {
  ui_test::ImmTestHarness h;
  CtxSingleton guard(h);
  auto notice = toast::send_info(h.context(), "Hover me", 1.f);
  h.coll.merge_entity_arrays();
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(0.f);
  const auto rect = notice.cmp().rect();
  h.context().mouse.pos = {rect.x + rect.width / 2.f,
                           rect.y + rect.height / 2.f};
  h.context().mouse.just_pressed = false;
  layout.once(0.f);
  CHECK(notice.ent().get<toast::Toast>().hovered);
  toast::ToastUpdateSystem update;
  update.for_each_with(notice.ent(), notice.ent().get<toast::Toast>(), 5.f);
  CHECK(!notice.ent().get<toast::Toast>().is_expired());
  CHECK_APPROX(notice.ent().get<toast::Toast>().elapsed, 0.f);
  h.context().mouse.just_pressed = true;
  layout.once(0.f);
  CHECK(notice.ent().get<toast::Toast>().is_expired());
  h.context().mouse.just_pressed = false;
}

TEST(queue_renderer_mirrors_the_notification_queue) {
  ui_test::ImmTestHarness h;
  notifications::Queue queue(2);
  const auto comms = queue.post({.sender = "COMMS",
                                 .lines = {"Signal weak."},
                                 .key = "comms",
                                 .duration = 0.f});
  const auto system = queue.post("SYSTEM", "Scanner ready", 8.f);
  toast::QueueRenderer renderer;
  renderer.sync(h.context(), queue);
  EntityHelper::merge_entity_arrays();
  // Not a global count: earlier cases may still own UI toasts.
  CHECK(renderer.entity_for(comms).has_value());
  CHECK(renderer.entity_for(system).has_value());
  const auto comms_entity = renderer.entity_for(comms);
  CHECK(comms_entity.has_value());

  // Time comes from the queue alone; the update system mustn't age it twice.
  queue.update(2.f);
  renderer.sync(h.context(), queue);
  auto &entity = UICollectionHolder::getEntityForIDEnforce(*comms_entity);
  toast::ToastUpdateSystem update;
  update.for_each_with(entity, entity.get<toast::Toast>(), 5.f);
  CHECK_APPROX(entity.get<toast::Toast>().elapsed, 2.f);
  CHECK(entity.get<toast::Toast>().message == "COMMS: Signal weak.");

  // A replacement updates the same entity rather than stacking a new toast.
  queue.post({.sender = "COMMS",
              .lines = {"MAYDAY", "Ball loose."},
              .priority = 9,
              .key = "comms",
              .duration = 0.f});
  renderer.sync(h.context(), queue);
  CHECK(renderer.entity_for(comms) == comms_entity);
  CHECK(entity.get<toast::Toast>().message == "COMMS: MAYDAY Ball loose.");
  CHECK_APPROX(entity.get<toast::Toast>().elapsed, 0.f);

  // Click dismissal, as the layout system records it, reaches the queue.
  entity.get<toast::Toast>().dismiss();
  renderer.sync(h.context(), queue);
  CHECK(queue.find(comms) == nullptr);
  CHECK(!renderer.entity_for(comms).has_value());
  CHECK(entity.cleanup);
}

TEST(enter_and_exit_take_the_same_time_whatever_the_dwell) {
  ui_test::ImmTestHarness h;
  CtxSingleton guard(h);
  ToastMotionGuard motion_guard;
  auto brief = toast::send_info(h.context(), "Brief", 3.f);
  auto long_lived = toast::send_info(h.context(), "Long lived", 10.f);
  EntityHelper::merge_entity_arrays();
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(1.f / 60.f);
  CHECK(brief.ent().get<HasOpacity>().value < 0.05f);
  step_toast(brief.ent(), 0.125f);
  step_toast(long_lived.ent(), 0.125f);
  layout.once(1.f / 60.f);
  const float mid = brief.ent().get<HasOpacity>().value;
  CHECK(mid > 0.2f && mid < 1.f);
  CHECK_APPROX(long_lived.ent().get<HasOpacity>().value, mid);
  step_toast(brief.ent(), 0.2f);
  step_toast(long_lived.ent(), 0.2f);
  CHECK(brief.ent().get<toast::Toast>().phase == toast::Toast::Phase::Visible);
  // Both dwells run out; count the frames each exit then takes.
  brief.ent().get<toast::Toast>().elapsed = 3.f;
  long_lived.ent().get<toast::Toast>().elapsed = 10.f;
  auto exit_frames = [](Entity &e) {
    int frames = 0;
    toast::ToastUpdateSystem update;
    while (!e.get<toast::Toast>().is_expired() && frames < 600) {
      update.for_each_with(e, e.get<toast::Toast>(), 1.f / 60.f);
      frames++;
    }
    return frames;
  };
  const int brief_frames = exit_frames(brief.ent());
  const int long_frames = exit_frames(long_lived.ent());
  CHECK(brief_frames == long_frames);
  CHECK(std::abs(brief_frames - 13) <= 1); // 200ms exit + the step that starts it
}

TEST(dismiss_leaves_instead_of_vanishing_and_a_resend_revives_it) {
  ui_test::ImmTestHarness h;
  CtxSingleton guard(h);
  ToastMotionGuard motion_guard;
  auto notice = toast::send_info(h.context(), "Saved", 30.f);
  EntityHelper::merge_entity_arrays();
  step_toast(notice.ent(), 0.3f);
  notice.ent().get<toast::Toast>().dismiss();
  CHECK(notice.ent().get<toast::Toast>().is_exiting());
  CHECK(!notice.ent().get<toast::Toast>().is_expired());
  step_toast(notice.ent(), 0.08f);
  const float fading = notice.ent().get<toast::Toast>().presence();
  CHECK(fading > 0.f && fading < 1.f);
  auto again = toast::send_info(h.context(), "Saved", 30.f);
  CHECK(again.ent().id == notice.ent().id);
  CHECK(!notice.ent().get<toast::Toast>().is_exiting());
  CHECK_APPROX(notice.ent().get<toast::Toast>().presence(), fading);
  step_toast(notice.ent(), 0.4f);
  CHECK_APPROX(notice.ent().get<toast::Toast>().presence(), 1.f);
}

TEST(siblings_glide_into_the_gap_while_a_toast_fades) {
  ui_test::ImmTestHarness h;
  CtxSingleton guard(h);
  ToastMotionGuard motion_guard;
  auto first = toast::send_info(h.context(), "First", 30.f);
  EntityHelper::merge_entity_arrays();
  auto second = toast::send_info(h.context(), "Second", 30.f);
  EntityHelper::merge_entity_arrays();
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(1.f / 60.f);
  step_toast(first.ent(), 0.3f);
  step_toast(second.ent(), 0.3f);
  layout.once(1.f / 60.f);
  const float above = second.cmp().rect().y;
  const float bottom = first.cmp().rect().y;
  CHECK(above < bottom - 10.f);
  first.ent().get<toast::Toast>().dismiss();
  layout.once(1.f / 60.f);
  CHECK_APPROX(second.cmp().rect().y, above); // target moved, toast has not
  step_toast(first.ent(), 0.07f);
  step_toast(second.ent(), 0.07f);
  layout.once(1.f / 60.f);
  CHECK(first.ent().get<toast::Toast>().is_exiting());
  CHECK(second.cmp().rect().y > above + 2.f);
  CHECK(second.cmp().rect().y < bottom - 2.f);
  step_toast(first.ent(), 1.f);
  step_toast(second.ent(), 1.f);
  layout.once(1.f / 60.f);
  CHECK_APPROX(second.cmp().rect().y, bottom);
}

namespace {
void swipe(ui_test::ImmTestHarness &h, Entity &e, float dx, int frames) {
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(1.f / 60.f);
  const auto r = e.get<UIComponent>().rect();
  h.context().mouse.pos = {r.x + r.width / 2.f, r.y + r.height / 2.f};
  h.context().mouse.just_pressed = true;
  h.context().mouse.left_down = true;
  layout.once(1.f / 60.f);
  h.context().mouse.just_pressed = false;
  for (int i = 0; i < frames; i++) {
    h.context().mouse.pos.x += dx / float(frames);
    layout.once(1.f / 60.f);
  }
  h.context().mouse.left_down = false;
  h.context().mouse.just_released = true;
  layout.once(1.f / 60.f);
  h.context().mouse.just_released = false;
}
} // namespace

TEST(slow_swipe_past_the_line_dismisses_and_carries_on_out) {
  ui_test::ImmTestHarness h;
  CtxSingleton guard(h);
  ToastMotionGuard motion_guard;
  auto notice = toast::send(h.context(), toast::Level::Info, "Swipe me",
                            {.duration = 30.f, .swipe_dismiss = true});
  EntityHelper::merge_entity_arrays();
  step_toast(notice.ent(), 0.3f);
  swipe(h, notice.ent(), 170.f, 30); // slow: velocity alone would not do it
  auto &t = notice.ent().get<toast::Toast>();
  CHECK(t.is_exiting());
  CHECK(t.swipe_track.target() > 170.f);
  step_toast(notice.ent(), 0.1f);
  CHECK(t.swipe_track.value() > 170.f);
  step_toast(notice.ent(), 0.2f);
  CHECK(t.is_expired());
}

TEST(short_quick_flick_dismisses_but_a_short_slow_drag_springs_back) {
  ui_test::ImmTestHarness h;
  CtxSingleton guard(h);
  ToastMotionGuard motion_guard;
  auto slow = toast::send(h.context(), toast::Level::Info, "Slow",
                          {.duration = 30.f, .swipe_dismiss = true});
  EntityHelper::merge_entity_arrays();
  step_toast(slow.ent(), 0.3f);
  swipe(h, slow.ent(), 40.f, 30);
  auto &st = slow.ent().get<toast::Toast>();
  CHECK(!st.is_exiting());
  step_toast(slow.ent(), 0.05f);
  CHECK(st.swipe_track.value() < 40.f && st.swipe_track.value() > 0.f);
  step_toast(slow.ent(), 1.f);
  CHECK(std::fabs(st.swipe_track.value()) < 1.f);

  auto fast = toast::send(h.context(), toast::Level::Info, "Fast",
                          {.duration = 30.f, .swipe_dismiss = true});
  EntityHelper::merge_entity_arrays();
  step_toast(fast.ent(), 0.3f);
  swipe(h, fast.ent(), 40.f, 2); // same distance, flick speed
  CHECK(fast.ent().get<toast::Toast>().is_exiting());
}

TEST(pinned_toast_stays_and_long_messages_earn_more_time) {
  ui_test::ImmTestHarness h;
  auto pinned = toast::send(h.context(), toast::Level::Warning, "Disk full",
                            {.duration = 0.2f, .pinned = true});
  EntityHelper::merge_entity_arrays();
  step_toast(pinned.ent(), 2.f);
  CHECK(!pinned.ent().get<toast::Toast>().is_expired());
  CHECK_APPROX(pinned.ent().get<toast::Toast>().progress(), 1.f);
  pinned.ent().get<toast::Toast>().dismiss();
  CHECK(pinned.ent().get<toast::Toast>().is_expired());

  auto brief = toast::send(h.context(), toast::Level::Info, "Saved",
                           {.length_scaled_duration = true});
  auto wordy = toast::send(
      h.context(), toast::Level::Info,
      "The warehouse upload finished but three photos could not be matched "
      "to a room and need a person to review them before Friday afternoon",
      {.length_scaled_duration = true});
  CHECK_APPROX(brief.ent().get<toast::Toast>().duration, 3.f);
  CHECK(wordy.ent().get<toast::Toast>().duration > 7.f);
}

TEST(pause_freezes_a_toast_and_time_scale_moves_it) {
  ui_test::ImmTestHarness h;
  ToastMotionGuard motion_guard;
  auto notice = toast::send_info(h.context(), "Paused", 30.f);
  EntityHelper::merge_entity_arrays();
  motion::pause(true);
  step_toast(notice.ent(), 2.f);
  CHECK_APPROX(notice.ent().get<toast::Toast>().elapsed, 0.f);
  CHECK_APPROX(notice.ent().get<toast::Toast>().presence(), 0.f);
  motion::pause(false);
  motion::set_time_scale(2.f);
  step_toast(notice.ent(), 0.1f);
  CHECK(std::fabs(notice.ent().get<toast::Toast>().elapsed - 0.2f) < 0.01f);
  motion::set_time_scale(1.f);
  // Raw-dt callers get the same clock; this is the bug fix, not the opt-in.
  toast::MOTION.reset();
  auto plain = toast::send_info(h.context(), "Plain", 30.f);
  motion::pause(true);
  step_toast(plain.ent(), 1.f);
  CHECK_APPROX(plain.ent().get<toast::Toast>().elapsed, 0.f);
}

TEST(reduced_motion_keeps_a_short_fade_and_drops_the_travel) {
  ui_test::ImmTestHarness h;
  CtxSingleton guard(h);
  ToastMotionGuard motion_guard;
  motion::set_reduced(true);
  auto notice = toast::send_info(h.context(), "Calm", 30.f);
  EntityHelper::merge_entity_arrays();
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(1.f / 60.f);
  const float resting_y = notice.cmp().rect().y;
  step_toast(notice.ent(), 0.05f);
  layout.once(1.f / 60.f);
  CHECK_APPROX(notice.cmp().rect().y, resting_y);
  CHECK(notice.ent().get<HasOpacity>().value > 0.f);
  CHECK(notice.ent().get<HasOpacity>().value < 1.f);
  step_toast(notice.ent(), 0.12f); // past 150ms, well before the 250ms enter
  CHECK_APPROX(notice.ent().get<toast::Toast>().presence(), 1.f);
  motion::set_instant(true);
  notice.ent().get<toast::Toast>().dismiss();
  CHECK(notice.ent().get<toast::Toast>().is_expired());
}

TEST(without_the_opt_in_nothing_about_a_toast_changed) {
  ui_test::ImmTestHarness h;
  auto notice = toast::send_info(h.context(), "Ordinary", 30.f);
  CHECK(!notice.ent().get<toast::Toast>().motion_cfg.has_value());
  notice.ent().get<toast::Toast>().dismiss();
  CHECK(notice.ent().get<toast::Toast>().is_expired());
}

TEST(the_queue_owns_the_dwell_and_the_toast_owns_the_motion) {
  ui_test::ImmTestHarness h;
  notifications::Queue queue(4); // more than toast::MAX_VISIBLE
  std::vector<notifications::Id> ids;
  for (int i = 0; i < 4; i++)
    ids.push_back(queue.post("LAB", "Item " + std::to_string(i), 2.f));
  toast::QueueRenderer renderer;
  renderer.style = toast::ToastStyle{.render_layer = 123, .icon = ">>"};
  renderer.motion = toast::Motion{};
  renderer.sync(h.context(), queue);
  EntityHelper::merge_entity_arrays();
  for (auto id : ids)
    CHECK(renderer.entity_for(id).has_value());
  auto &entity = UICollectionHolder::getEntityForIDEnforce(*renderer.entity_for(ids[0]));
  CHECK(entity.get<toast::Toast>().render_layer == 123);
  CHECK(entity.get<toast::Toast>().message.starts_with(">> LAB:"));
  CHECK_APPROX(entity.get<toast::Toast>().presence(), 0.f);
  // Presence runs here; the dwell doesn't move until the queue says so.
  step_toast(entity, 0.4f);
  CHECK_APPROX(entity.get<toast::Toast>().presence(), 1.f);
  CHECK_APPROX(entity.get<toast::Toast>().elapsed, 0.f);

  queue.update(3.f);
  renderer.sync(h.context(), queue);
  CHECK(queue.empty());
  CHECK(renderer.entity_for(ids[0]).has_value()); // still leaving
  CHECK(entity.get<toast::Toast>().is_exiting());
  step_toast(entity, 0.4f);
  CHECK(entity.cleanup);
  renderer.sync(h.context(), queue);
  CHECK(!renderer.entity_for(ids[0]).has_value());
}

TEST(the_direct_cap_takes_neither_pinned_nor_queue_toasts) {
  ui_test::ImmTestHarness h;
  auto pinned = toast::send(h.context(), toast::Level::Warning, "Disk full",
                            {.pinned = true,
                             .style = {.render_layer = 124}});
  CHECK(pinned.ent().get<toast::Toast>().render_layer == 124);
  notifications::Queue queue(1);
  const auto id = queue.post("COMMS", "Signal weak", 30.f);
  toast::QueueRenderer renderer;
  renderer.sync(h.context(), queue);
  EntityHelper::merge_entity_arrays();
  auto &queued = UICollectionHolder::getEntityForIDEnforce(*renderer.entity_for(id));
  for (int i = 0; i < toast::MAX_VISIBLE + 2; i++) {
    toast::send_info(h.context(), "Filler " + std::to_string(i), 30.f);
    EntityHelper::merge_entity_arrays();
  }
  CHECK(!pinned.ent().cleanup);
  CHECK(!queued.cleanup);
  // A direct send doesn't steal the queue's entity by matching its label.
  auto direct = toast::send_info(h.context(), queued.get<toast::Toast>().message, 30.f);
  CHECK(direct.ent().id != queued.id);
}

int main() { return ui_test::run_registered_tests("toast"); }

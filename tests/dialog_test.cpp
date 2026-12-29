// dialog_test.cpp
// Regression tests for the modal dialog family (confirm / confirm_danger /
// prompt). Locks the two layout bugs fixed during the dialog overhaul:
//   1. message body overlapping the button row (expand() was greedy), and
//   2. the rightmost action button escaping the panel (children()-width +
//      padding rendered wider than its allocated box).
//
// Build (from the afterhours repo root):
//   clang++ -std=c++23 -I.. -Ivendor tests/dialog_test.cpp -o /tmp/t && /tmp/t

#include "ui_test_harness.h"

#include <afterhours/src/plugins/modal.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

// Dialogs need the ModalRoot singleton (modal_impl throws without it). Put it on
// a permanent entity so it survives the per-test UI-collection cleanup.
static void ensure_modal_singleton() {
  if (!EntityHelper::has_singleton<modal::ModalRoot>()) {
    Entity &e = EntityHelper::createPermanentEntity();
    modal::detail::init_singleton(e);
  }
}

// Assert the standard dialog layout invariants: message sits fully above the
// button row (no overlap) and every action button stays inside the panel.
static void check_dialog_layout(ImmTestHarness &h, size_t expected_buttons) {
  UIComponent *panel = h.find("modal");
  UIComponent *msg = h.find("dialog_message");
  UIComponent *row = h.find("dialog_buttons");
  CHECK(panel != nullptr);
  CHECK(msg != nullptr);
  CHECK(row != nullptr);
  if (!panel || !msg || !row)
    return;

  // 1. Message ends at or above the button row (no overlap).
  CHECK(msg->rect().y + msg->rect().height <= row->rect().y + 2.f);

  // 2. Expected number of buttons, each within the panel's right edge.
  CHECK(row->children.size() == expected_buttons);
  float panel_right = panel->rect().x + panel->rect().width;
  for (EntityID cid : row->children) {
    UIComponent &b = AutoLayout::to_cmp_static(cid);
    CHECK(b.rect().x + b.rect().width <= panel_right + 2.f);
  }

  // 3. The button row fits vertically too. Only the horizontal edge was
  // checked before, so a dialog declared shorter than its own content -- which
  // every variant was -- passed while the row hung out of the bottom.
  float panel_bottom = panel->rect().y + panel->rect().height;
  CHECK(row->rect().y + row->rect().height <= panel_bottom + 2.f);
}

TEST(confirm_dialog_message_above_buttons) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  modal::confirm(h.context(), mk(h.root(), 0), open, "Apply changes?",
                 "This is a reasonably long confirmation message that should "
                 "wrap across several lines inside the dialog panel.",
                 "Apply", "Cancel");
  h.layout_only();
  check_dialog_layout(h, /*expected_buttons=*/2);
}

TEST(confirm_danger_lays_out_two_buttons) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  modal::confirm_danger(h.context(), mk(h.root(), 0), open, "Delete save?",
                        "This permanently deletes the file and cannot be undone.",
                        "Delete", "Cancel");
  h.layout_only();
  check_dialog_layout(h, /*expected_buttons=*/2);
}

// NOTE: prompt() embeds a text_input, which requires a fuller InputAction enum
// (TextEnd/MenuBack/... for cursor + editing) than the harness's minimal
// TestInputAction. Its layout reuses the same dialog_message/dialog_button
// helpers exercised above, and it is validated visually by the dialog_prompt
// headless showcase, so it isn't unit-tested here.


TEST(custom_panel_keeps_modal_lifecycle_and_focus_restore) {
  ImmTestHarness h;
  ensure_modal_singleton();
  auto &stack = modal::detail::get_modal_root().modal_stack;
  stack.clear();
  auto trigger = button(h.context(), mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  auto config = ModalConfig{}.with_show_close_button(false).with_panel(
      ComponentConfig{}.with_size({pixels(320), pixels(160)})
          .with_absolute_position(40, 60).with_corner_radius(0)
          .with_padding(Padding::all(pixels(0))).with_debug_name("custom_panel"));
  auto emit = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), open, config); };
  auto panel = emit();
  h.layout_only();
  CHECK(modal::top_modal() == panel.ent().id);
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().is_input_allowed(panel.ent().id));
  CHECK_APPROX(panel.cmp().rect().x, 40.f);
  CHECK_APPROX(panel.cmp().rect().y, 60.f);
  CHECK_APPROX(panel.cmp().rect().width, 320.f);
  auto action = button(h.context(), mk(panel.ent(), 1), ComponentConfig{}.with_label("Close"));
  h.context().set_focus(action.ent().id);
  panel.cmp().children.clear();
  CHECK(modal::detail::is_entity_in_tree(panel.ent().id, action.ent().id));
  open = false;
  h.begin_frame();
  emit();
  CHECK(stack.empty());
  CHECK(h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().focus_id == trigger.ent().id);
}

TEST(closing_a_covered_modal_preserves_top_modal_focus) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool lower_open = true, upper_open = true;
  auto config = ModalConfig{}.with_show_close_button(false);
  auto emit_lower = [&] { return afterhours::modal(h.context(), mk(h.root(), 1), lower_open, config); };
  auto lower = emit_lower();
  auto upper = afterhours::modal(h.context(), mk(h.root(), 2), upper_open, config);
  auto action = button(h.context(), mk(upper.ent(), 0), ComponentConfig{}.with_label("Close"));
  h.context().set_focus(action.ent().id);
  h.layout_only();
  h.begin_frame();
  lower_open = false;
  emit_lower();
  CHECK(modal::top_modal() == upper.ent().id);
  CHECK(h.context().focus_id == action.ent().id);
  CHECK(!h.context().is_input_allowed(lower.ent().id));
  CHECK(h.context().is_input_allowed(action.ent().id));
}

TEST(omitted_modal_releases_its_input_gate_and_focus) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  auto trigger = button(h.context(), mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  auto panel = afterhours::modal(h.context(), mk(h.root(), 0), open,
                                ModalConfig{}.with_show_close_button(false));
  auto action = button(h.context(), mk(panel.ent(), 1), ComponentConfig{}.with_label("Close"));
  h.context().set_focus(action.ent().id);
  h.layout_only();
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(h.context_entity());
  panel.cmp().was_rendered_to_screen = false;
  modal::ModalInputBlockSystem<ui_test::TestInputAction> block;
  block.once(0);
  CHECK(!modal::is_active());
  CHECK(h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().focus_id == trigger.ent().id);
  CHECK(!panel.ent().get<modal::Modal>().was_open_last_frame);
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

TEST(modal_backdrop_and_default_panel_ignore_offset_parent) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  auto parent = div(h.context(), mk(h.root(), 0), ComponentConfig{}
      .with_size({pixels(600), pixels(400)}).with_absolute_position(180, 90)
      .with_padding(Padding::all(pixels(24))));
  bool open = true;
  auto panel = afterhours::modal(h.context(), mk(parent.ent(), 0), open,
      ModalConfig{}.with_size(pixels(320), pixels(160)).with_show_close_button(false));
  h.layout_only();
  auto *backdrop = h.find("modal_backdrop");
  CHECK(backdrop != nullptr);
  CHECK_APPROX(backdrop->rect().x, 0.f);
  CHECK_APPROX(backdrop->rect().y, 0.f);
  CHECK_APPROX(backdrop->rect().width, 800.f);
  CHECK_APPROX(backdrop->rect().height, 600.f);
  CHECK_APPROX(panel.cmp().rect().x, 240.f);
  CHECK_APPROX(panel.cmp().rect().y, 220.f);
}

TEST(backdrop_release_belongs_to_the_modal_present_on_press) {
  for (bool close_between : {false, true}) {
    ImmTestHarness h;
    ensure_modal_singleton();
    modal::detail::get_modal_root().modal_stack.clear();
    EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(h.context_entity());
    modal::ModalCloseWatcherSystem<ui_test::TestInputAction> watcher;
    auto config = ModalConfig{}.with_size(pixels(320), pixels(160))
        .with_closed_by(ClosedBy::Any).with_show_close_button(false);
    bool first_open = true;
    auto emit_first = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), first_open, config); };
    emit_first(); h.layout_only(); watcher.once(0);
    h.context().mouse.pos = {10, 10};
    h.context().mouse.just_pressed = true;
    watcher.once(0);
    h.context().mouse.just_pressed = false;
    if (close_between) {
      first_open = false;
      h.begin_frame(); emit_first(); h.layout_only(); watcher.once(0);
    }
    bool next_open = true;
    auto next = afterhours::modal(h.context(), mk(h.root(), 1), next_open, config);
    h.layout_only();
    h.context().mouse.just_released = true;
    watcher.once(0);
    CHECK(!next.ent().get<modal::Modal>().pending_close);
    h.context().mouse.just_released = false;
    h.context().mouse.just_pressed = true;
    watcher.once(0);
    h.context().mouse.just_pressed = false;
    h.context().mouse.just_released = true;
    watcher.once(0);
    CHECK(next.ent().get<modal::Modal>().pending_close);
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<ui_test::TestInputAction>>());
  }
}

TEST(default_modal_is_not_light_dismissed_by_backdrop) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(h.context_entity());
  modal::ModalCloseWatcherSystem<ui_test::TestInputAction> watcher;
  bool open = true;
  auto panel = afterhours::modal(h.context(), mk(h.root(), 0), open,
      ModalConfig{}.with_size(pixels(320), pixels(160))
          .with_show_close_button(false));
  h.layout_only(); watcher.once(0);
  CHECK(panel.ent().get<modal::Modal>().closed_by == ClosedBy::CloseRequest);
  h.context().mouse.pos = {10, 10};
  h.context().mouse.just_pressed = true;
  watcher.once(0);
  h.context().mouse.just_pressed = false;
  h.context().mouse.just_released = true;
  watcher.once(0);
  CHECK(!panel.ent().get<modal::Modal>().pending_close);
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

TEST(opening_press_does_not_light_dismiss_its_new_modal) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(h.context_entity());
  modal::ModalCloseWatcherSystem<ui_test::TestInputAction> watcher;
  watcher.once(0);
  h.context().mouse.pos = {10, 10};
  h.context().mouse.just_pressed = true;
  bool open = true;
  auto panel = afterhours::modal(h.context(), mk(h.root(), 0), open,
      ModalConfig{}.with_size(pixels(320), pixels(160))
          .with_closed_by(ClosedBy::Any).with_show_close_button(false));
  h.layout_only(); watcher.once(0);
  h.context().mouse.just_pressed = false;
  h.context().mouse.just_released = true;
  watcher.once(0);
  CHECK(!panel.ent().get<modal::Modal>().pending_close);
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

TEST(modal_inherits_the_app_family_and_uses_a_pixel_panel_radius) {
  ui_test::ImmTestHarness h;
  auto &defaults = UIStylingDefaults::get();
  const auto saved_name = defaults.default_font_name;
  const auto saved_size = defaults.default_font_size;
  UIStylingDefaults::get().set_default_font("Interface", pixels(20));
  ensure_modal_singleton();
  bool open = true;
  auto panel = afterhours::modal(h.context(), mk(h.root(), 0), open,
      ModalConfig{}.with_title("Settings"));
  h.layout_only();
  const auto *title = h.find("modal_title");
  CHECK(title != nullptr);
  if (title) {
    CHECK(title->font_name == "Interface");
    CHECK(title->font_weight == colors::FontWeight::Bold);
  }
  CHECK(panel.ent().get<HasRoundedCorners>().radius_px.has_value());
  CHECK_APPROX(panel.ent().get<HasRoundedCorners>().radius_px.value_or(-1.f),
               h.context().theme.panel_corner_radius);
  CHECK(panel.ent().has<HasBorder>());
  defaults.set_default_font(saved_name, saved_size);
}

TEST(explicit_modal_panel_styling_is_preserved) {
  ui_test::ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  const Color custom{80, 34, 62, 255};
  auto panel = afterhours::modal(h.context(), mk(h.root(), 0), open,
      ModalConfig{}.with_panel(ComponentConfig{}
          .with_size({pixels(300), pixels(200)})
          .with_custom_background(custom).with_corner_radius(3.f)));
  CHECK_APPROX(panel.ent().get<HasRoundedCorners>().radius_px.value_or(-1.f), 3.f);
  const auto actual = panel.ent().get<HasColor>().color();
  CHECK(actual.r == custom.r && actual.g == custom.g && actual.b == custom.b &&
        actual.a == custom.a);
  CHECK(!panel.ent().has<HasBorder>());
}

TEST(modal_chrome_inherits_or_overrides_adaptive_scaling) {
  auto &defaults = UIStylingDefaults::get();
  const auto saved_mode = defaults.scaling_mode;
  for (bool context_override : {false, true}) {
    ImmTestHarness h;
    defaults.scaling_mode = context_override ? ScalingMode::Proportional : ScalingMode::Adaptive;
    h.context().scaling_mode = context_override
        ? std::optional{ScalingMode::Adaptive} : std::nullopt;
    auto *resolution = EntityHelper::get_singleton_cmp<window_manager::ProvidesCurrentResolution>();
    const auto saved_resolution = resolution->current_resolution;
    resolution->current_resolution = {1920, 1080};
    ensure_modal_singleton();
    modal::detail::get_modal_root().modal_stack.clear();
    bool open = true;
    afterhours::modal(h.context(), mk(h.root(), 0), open,
        ModalConfig{}.with_size(pixels(420), pixels(400)).with_title("About this theme"));
    h.layout_only(false, {1920, 1080});
    auto *header = h.find("modal_header");
    auto *close = h.find("modal_close");
    auto *title = h.find("modal_title");
    CHECK(header && close && title);
    if (header && close && title) {
      CHECK_APPROX(header->rect().height, 36.f);
      CHECK_APPROX(close->rect().width, 36.f);
      CHECK_APPROX(close->rect().height, 36.f);
      CHECK(title->font_size.dim == Dim::Pixels);
      CHECK_APPROX(title->font_size.value, 25.f);
      CHECK(title->rect().x + title->rect().width <= close->rect().x + 1.f);
    }
    resolution->current_resolution = saved_resolution;
  }
  defaults.scaling_mode = saved_mode;
}

// The backdrop div is the only backdrop; no render system redraws it.
TEST(modal_registers_no_backdrop_render_system) {
  SystemManager sm;
  modal::register_render_systems<ui_test::TestInputAction>(sm);
  CHECK(sm.render_systems_.empty());
}

// Two stacked modals build exactly one backdrop div each.
TEST(stacked_modals_have_one_backdrop_each) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool open_a = true;
  bool open_b = true;
  modal::confirm(h.context(), mk(h.root(), 0), open_a, "First?", "msg", "OK",
                 "Cancel");
  modal::confirm(h.context(), mk(h.root(), 1), open_b, "Second?", "msg",
                 "OK", "Cancel");
  h.layout_only();

  int backdrops = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "modal_backdrop" &&
        !e->has<ShouldHide>())
      backdrops++;
  }
  CHECK(backdrops == 2);
}

// R-172: every close path must hand the background its clicks back on the
// next frame. Open the modal, prove the gate blocks the trigger, close via
// one path, run a frame, prove the trigger is clickable again.
// Frame bookkeeping follows the shipped order: user systems run, then the
// post-update pass clears visibility and re-marks only what was built (here
// layout_only() marks everything, so an unbuilt modal is unmarked by hand),
// then the input-block system syncs the gate.

TEST(modal_gate_releases_after_programmatic_close) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  auto trigger = button(h.context(), mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  bool open = true;
  auto emit = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), open,
                                              ModalConfig{}.with_show_close_button(false)); };
  auto panel = emit();
  h.layout_only();
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  modal::close(panel.ent().id, DialogResult::Confirmed);
  h.begin_frame();
  emit();  // modal_impl consumes pending_close -> open=false -> finish_close
  h.layout_only();
  CHECK(modal::detail::get_modal_root().modal_stack.empty());
  CHECK(h.context().is_input_allowed(trigger.ent().id));
}

TEST(modal_gate_releases_after_watcher_dismiss) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(h.context_entity());
  modal::ModalCloseWatcherSystem<ui_test::TestInputAction> watcher;
  auto trigger = button(h.context(), mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  bool open = true;
  auto emit = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), open,
                                              ModalConfig{}.with_show_close_button(false)); };
  auto panel = emit();
  h.layout_only(); watcher.once(0);
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  h.context().last_action = ui_test::TestInputAction::MenuBack;
  watcher.once(0);
  CHECK(panel.ent().get<modal::Modal>().pending_close);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(modal::detail::get_modal_root().modal_stack.empty());
  CHECK(h.context().is_input_allowed(trigger.ent().id));
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

TEST(modal_gate_releases_when_modal_stops_being_built) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(h.context_entity());
  modal::ModalInputBlockSystem<ui_test::TestInputAction> block;
  auto trigger = button(h.context(), mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  auto panel = afterhours::modal(h.context(), mk(h.root(), 0), open,
                                 ModalConfig{}.with_show_close_button(false));
  auto action = button(h.context(), mk(panel.ent(), 1), ComponentConfig{}.with_label("Close"));
  h.context().set_focus(action.ent().id);
  h.layout_only(); block.once(0);
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  // Next frame the caller no longer builds the modal at all (modal_impl never
  // runs), so layout marks everything except the unbuilt panel.
  h.begin_frame();
  button(h.context(), mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  h.layout_only();
  panel.cmp().was_rendered_to_screen = false;  // ClearVisibity + TrackIf
  block.once(0);
  CHECK(modal::detail::get_modal_root().modal_stack.empty());
  CHECK(h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().focus_id == trigger.ent().id);
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

TEST(modal_gate_releases_when_closed_from_another_call_site) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(h.context_entity());
  modal::ModalInputBlockSystem<ui_test::TestInputAction> block;
  auto trigger = button(h.context(), mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  bool open = true;
  auto emit_a = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), open,
                                                ModalConfig{}.with_show_close_button(false)); };
  auto panel_a = emit_a();
  h.layout_only(); block.once(0);
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  // Next frame the owning screen is gone: the close runs from a different
  // call site (different file/line/function -> different entity), so the
  // open=false never reaches panel_a and panel_a is never built again.
  h.begin_frame();
  bool closed_open = false;
  auto panel_b = afterhours::modal(h.context(), mk(h.root(), 1), closed_open,
                                   ModalConfig{}.with_show_close_button(false));
  CHECK(panel_b.ent().id != panel_a.ent().id);
  button(h.context(), mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  h.layout_only();
  panel_a.cmp().was_rendered_to_screen = false;  // unbuilt: no render cmd
  block.once(0);
  CHECK(modal::detail::get_modal_root().modal_stack.empty());
  CHECK(h.context().is_input_allowed(trigger.ent().id));
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}


namespace {
// The frame loop the systems would run: tracks advance on fixed dt, then
// the caller emits the modal again.
void advance_modal_tracks(ImmTestHarness &h, float seconds) {
  h.coll.merge_entity_arrays();
  for (float done = 0.f; done < seconds - 1e-6f;) {
    const float dt = std::min(1.f / 60.f, seconds - done);
    for (auto &e : h.coll.get_entities())
      if (e && e->has<motion::HasTracks>())
        e->get<motion::HasTracks>().advance(dt);
    done += dt;
  }
}
std::vector<float> backdrop_opacities(ImmTestHarness &h) {
  h.coll.merge_entity_arrays();
  std::vector<float> out;
  for (auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == "modal_backdrop" &&
        !e->has<ShouldHide>())
      out.push_back(e->has<HasOpacity>() ? e->get<HasOpacity>().value : 1.f);
  return out;
}
ModalConfig slow_overlay(ModalAnchor anchor) {
  return ModalConfig{}
      .with_size(pixels(280), pixels(300))
      .with_anchor(anchor)
      .with_show_close_button(false)
      .with_motion(motion::ease(0.6f, motion::ease_drawer()),
                   motion::ease(0.6f, motion::ease_drawer()))
      .with_overlay_motion();
}
struct ReducedGuard {
  explicit ReducedGuard(bool on) { motion::set_reduced(on); }
  ~ReducedGuard() { motion::set_reduced(false); }
};
} // namespace

TEST(edge_modals_slide_in_opaque_and_centred_ones_scale) {
  for (auto anchor : {ModalAnchor::Right, ModalAnchor::Bottom,
                      ModalAnchor::Left, ModalAnchor::Top}) {
    ImmTestHarness h;
    ensure_modal_singleton();
    modal::detail::get_modal_root().modal_stack.clear();
    bool open = true;
    auto config = slow_overlay(anchor);
    auto emit = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), open, config); };
    auto panel = emit();
    advance_modal_tracks(h, 0.15f);
    h.begin_frame(); emit(); h.layout_only();
    const auto &mods = panel.ent().get<HasUIModifiers>();
    const float travel = (anchor == ModalAnchor::Left ||
                          anchor == ModalAnchor::Right) ? mods.translate_x
                                                         : mods.translate_y;
    const float way = (anchor == ModalAnchor::Left ||
                       anchor == ModalAnchor::Top) ? -1.f : 1.f;
    CHECK(way * travel > 20.f);          // still out towards its edge
    CHECK(way * travel < 300.f);
    CHECK_APPROX(panel.ent().get<HasOpacity>().value, 1.f);
    advance_modal_tracks(h, 0.6f);
    h.begin_frame(); emit();
    CHECK(std::fabs(panel.ent().get<HasUIModifiers>().translate_x) < 1.f);
    CHECK(std::fabs(panel.ent().get<HasUIModifiers>().translate_y) < 1.f);
  }
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool open = true;
  auto config = slow_overlay(ModalAnchor::Center);
  auto emit = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), open, config); };
  auto panel = emit();
  advance_modal_tracks(h, 0.15f);
  h.begin_frame(); emit();
  CHECK(panel.ent().get<HasUIModifiers>().scale < 1.f);
  CHECK(panel.ent().get<HasUIModifiers>().scale >= 0.96f);
  CHECK(panel.ent().get<HasOpacity>().value > 0.f);
  CHECK(panel.ent().get<HasOpacity>().value < 1.f);
}

TEST(backdrop_leaves_before_the_panel_does) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool open = true;
  auto config = slow_overlay(ModalAnchor::Right);
  auto emit = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), open, config); };
  auto panel = emit();
  advance_modal_tracks(h, 0.8f);
  h.begin_frame(); emit();
  open = false;
  h.begin_frame(); emit();
  advance_modal_tracks(h, 0.17f);
  h.begin_frame(); emit();
  const auto dims = backdrop_opacities(h);
  CHECK(dims.size() == 1);
  CHECK(dims.front() < 0.01f);
  CHECK(panel.ent().get<modal::Modal>().exiting());
  CHECK(panel.ent().get<HasUIModifiers>().translate_x < 280.f);
}

TEST(stacked_and_swapped_modals_share_one_held_backdrop) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool a_open = true, b_open = false;
  auto a_config = slow_overlay(ModalAnchor::Center);
  auto b_config = slow_overlay(ModalAnchor::Right);
  auto emit = [&] {
    afterhours::modal(h.context(), mk(h.root(), 0), a_open, a_config);
    if (b_open || modal::detail::get_modal_root().modal_stack.size() > 1 ||
        backdrop_opacities(h).size() > 1)
      afterhours::modal(h.context(), mk(h.root(), 1), b_open, b_config);
  };
  emit();
  advance_modal_tracks(h, 0.8f);
  h.begin_frame(); emit();
  b_open = true; // stacked: two panels, still one dim between them
  h.begin_frame(); emit();
  auto dims = backdrop_opacities(h);
  CHECK(dims.size() == 2);
  CHECK(std::count_if(dims.begin(), dims.end(),
                      [](float v) { return v > 0.01f; }) == 1);
  CHECK_APPROX(*std::max_element(dims.begin(), dims.end()), 1.f);
  // Swap them: the lower leaves while the upper arrives, and the screen
  // never brightens or double-dims on the way.
  a_open = false;
  for (int i = 0; i < 8; i++) {
    h.begin_frame(); emit();
    dims = backdrop_opacities(h);
    CHECK(std::count_if(dims.begin(), dims.end(),
                        [](float v) { return v > 0.01f; }) <= 1);
    CHECK(*std::max_element(dims.begin(), dims.end()) > 0.98f);
    advance_modal_tracks(h, 0.05f);
  }
}

TEST(covered_modal_recedes_and_comes_back) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool a_open = true, b_open = false;
  auto config = slow_overlay(ModalAnchor::Center);
  Entity *a = nullptr;
  auto emit = [&] {
    a = &afterhours::modal(h.context(), mk(h.root(), 0), a_open, config).ent();
    afterhours::modal(h.context(), mk(h.root(), 1), b_open, config);
  };
  emit();
  advance_modal_tracks(h, 0.8f);
  b_open = true;
  h.begin_frame(); emit();
  h.begin_frame(); emit(); // next frame the lower modal can see it's covered
  advance_modal_tracks(h, 1.2f);
  h.begin_frame(); emit();
  CHECK(std::fabs(a->get<HasUIModifiers>().scale - 0.96f) < 0.005f);
  CHECK(std::fabs(a->get<HasOpacity>().value - 0.75f) < 0.02f);
  b_open = false;
  h.begin_frame(); emit();
  h.begin_frame(); emit();
  advance_modal_tracks(h, 1.5f);
  h.begin_frame(); emit();
  CHECK(std::fabs(a->get<HasUIModifiers>().scale - 1.f) < 0.005f);
  CHECK_APPROX(a->get<HasOpacity>().value, 1.f);
}

TEST(an_exiting_modal_hands_clicks_back_and_finishes_early) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool open = true;
  // Plain with_motion on purpose: these two are bug fixes, not opt-ins.
  auto config = ModalConfig{}
      .with_size(pixels(300), pixels(200))
      .with_show_close_button(false)
      .with_motion(motion::ease(0.2f, motion::ease_out_strong()),
                   motion::ease(2.f, motion::ease_out_strong()));
  EntityID trigger_id = -1;
  auto emit = [&] {
    trigger_id = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open")).ent().id;
    return afterhours::modal(h.context(), mk(h.root(), 0), open, config);
  };
  emit();
  advance_modal_tracks(h, 0.3f);
  h.begin_frame(); emit(); h.layout_only();
  CHECK(!h.context().is_input_allowed(trigger_id));
  open = false;
  h.begin_frame(); emit();
  CHECK(modal::detail::get_modal_root().modal_stack.size() == 1);
  CHECK(h.context().is_input_allowed(trigger_id)); // clicks pass at once
  advance_modal_tracks(h, 1.f);
  h.begin_frame(); emit();
  CHECK(modal::detail::get_modal_root().modal_stack.size() == 1);
  advance_modal_tracks(h, 0.7f); // presence under .02, track had .3s left
  h.begin_frame(); emit();
  CHECK(modal::detail::get_modal_root().modal_stack.empty());
}

TEST(drawer_rubber_bands_then_springs_back_or_leaves_with_the_throw) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  h.context().dt = 1.f / 60.f;
  bool open = true;
  auto config = slow_overlay(ModalAnchor::Right);
  config.overlay_motion->drag_to_close = true;
  Entity *panel = nullptr;
  auto emit = [&] {
    panel = &afterhours::modal(h.context(), mk(h.root(), 0), open, config).ent();
    button(h.context(), mk(*panel, 3), ComponentConfig{}.with_label("Inside"));
    h.layout_only();
  };
  emit();
  advance_modal_tracks(h, 0.8f);
  h.begin_frame(); emit();
  auto &mouse = h.context().mouse;
  // A press on the button inside is the button's.
  const auto button_id = panel->get<UIComponent>().children.back();
  h.context().hot_id = button_id;
  mouse.pos = {660, 300}; mouse.just_pressed = true; mouse.left_down = true;
  h.begin_frame(); emit();
  CHECK(!panel->get<modal::Modal>().dragging);
  mouse.just_pressed = false; mouse.left_down = false;
  h.context().hot_id = h.context().ROOT;
  auto drag = [&](float dx, int frames) {
    mouse.pos = {660, 300}; mouse.just_pressed = true; mouse.left_down = true;
    h.begin_frame(); emit();
    mouse.just_pressed = false;
    for (int i = 0; i < frames; i++) {
      mouse.pos.x += dx / float(frames);
      h.begin_frame(); emit();
    }
  };
  drag(-200.f, 30); // far against the edge, slowly
  const float rubber = panel->get<HasUIModifiers>().translate_x;
  CHECK(rubber < -20.f);
  CHECK(rubber > -120.f); // compressed, not 200 and not dead
  mouse.left_down = false; mouse.just_released = true;
  h.begin_frame(); emit();
  mouse.just_released = false;
  CHECK(open);
  advance_modal_tracks(h, 1.2f);
  h.begin_frame(); emit();
  CHECK(std::fabs(panel->get<HasUIModifiers>().translate_x) < 2.f);

  drag(50.f, 2); // short, but thrown
  mouse.left_down = false; mouse.just_released = true;
  h.begin_frame(); emit();
  mouse.just_released = false;
  CHECK(!open);
  CHECK(panel->get<modal::Modal>().exit_from_drag);
  h.begin_frame(); emit();
  CHECK(panel->get<modal::Modal>().exiting());
  const float before = panel->get<HasUIModifiers>().translate_x;
  advance_modal_tracks(h, 0.1f);
  h.begin_frame(); emit();
  CHECK(panel->get<HasUIModifiers>().translate_x > before + 10.f);
}

TEST(reduced_motion_fades_a_drawer_without_sliding_it) {
  ReducedGuard reduced(true);
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool open = true;
  auto config = slow_overlay(ModalAnchor::Right);
  auto emit = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), open, config); };
  auto panel = emit();
  advance_modal_tracks(h, 0.05f);
  h.begin_frame(); emit();
  CHECK(std::fabs(panel.ent().get<HasUIModifiers>().translate_x) < 1.f);
  CHECK(panel.ent().get<HasOpacity>().value > 0.f);
  CHECK(panel.ent().get<HasOpacity>().value < 1.f);
  advance_modal_tracks(h, 0.12f); // 150ms, not the 600ms the caller asked for
  h.begin_frame(); emit();
  CHECK_APPROX(panel.ent().get<HasOpacity>().value, 1.f);
}

TEST(without_the_opt_in_a_modal_still_only_fades) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool open = true;
  auto config = ModalConfig{}
      .with_size(pixels(280), pixels(300)).with_anchor(ModalAnchor::Right)
      .with_show_close_button(false)
      .with_motion(motion::ease(0.6f, motion::ease_drawer()),
                   motion::ease(0.6f, motion::ease_drawer()));
  auto emit = [&] { return afterhours::modal(h.context(), mk(h.root(), 0), open, config); };
  auto panel = emit();
  advance_modal_tracks(h, 0.15f);
  h.begin_frame(); emit();
  CHECK(!panel.ent().has<HasUIModifiers>() ||
        panel.ent().get<HasUIModifiers>().translate_x == 0.f);
  CHECK(panel.ent().get<HasOpacity>().value < 1.f);
  const auto dims = backdrop_opacities(h);
  CHECK_APPROX(dims.front(), panel.ent().get<HasOpacity>().value);
}

TEST(a_preset_dialog_keeps_its_parts_and_gets_the_overlay_motion) {
  ImmTestHarness h;
  ensure_modal_singleton();
  modal::detail::get_modal_root().modal_stack.clear();
  bool open = true;
  const auto dialog = DialogConfig{}
      .with_debug_name_prefix("apply")
      .with_anchor(ModalAnchor::Right)
      .with_motion(motion::ease(0.6f, motion::ease_drawer()),
                   motion::ease(0.6f, motion::ease_drawer()))
      .with_overlay_motion();
  auto emit = [&] {
    return modal::confirm(h.context(), mk(h.root(), 0), open,
                          "Apply changes?", "The ledger moves.",
                          "Apply", "Cancel", dialog);
  };
  auto panel = emit();
  advance_modal_tracks(h, 0.15f);
  h.begin_frame(); emit(); h.layout_only();
  CHECK(h.find("apply/modal") != nullptr);
  CHECK(h.find("apply/dialog_message") != nullptr);
  CHECK(h.find("apply/modal_backdrop") != nullptr);
  CHECK(panel.ent().get<HasUIModifiers>().translate_x > 20.f);
  CHECK_APPROX(panel.ent().get<HasOpacity>().value, 1.f);
  advance_modal_tracks(h, 0.6f);
  h.begin_frame(); emit(); h.layout_only();
  CHECK(std::fabs(panel.ent().get<HasUIModifiers>().translate_x) < 1.f);
}

int main() { return ui_test::run_registered_tests("dialog tests"); }

// dialog_config_test.cpp
// DialogConfig for the convenience dialogs, plus the modal parts it rides on.
//
// The load-bearing cases are the ones a field-existence test would miss: an
// empty config must lay out exactly like no config, a configured dialog must
// still be centred and gated like a modal, and a part config must not be able
// to rename, relabel or lift the part off the modal's render layer. Left
// alignment and a zero action gap get their own case because neither is
// expressible as a ComponentConfig override -- apply_overrides_from reads
// both as unset.

#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/modal.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

static void ensure_modal_singleton() {
  if (!EntityHelper::has_singleton<modal::ModalRoot>()) {
    Entity &e = EntityHelper::createPermanentEntity();
    modal::detail::init_singleton(e);
  }
  modal::detail::get_modal_root().modal_stack.clear();
}

static Entity *find_ent(ImmTestHarness &h, const std::string &name) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}

static bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static std::string label_of(Entity *e) {
  return e && e->has<HasLabel>() ? e->get<HasLabel>().label : "<none>";
}

TEST(empty_config_lays_out_exactly_like_no_config) {
  struct Rects { Rectangle panel, title, body, neutral, primary; };
  std::vector<Rects> seen;
  for (bool empty_config : {false, true}) {
    ImmTestHarness h;
    ensure_modal_singleton();
    bool open = true;
    if (empty_config)
      modal::confirm(h.context(), mk(h.root(), 0), open, "Apply?", "Message.",
                     "Apply", "Cancel", DialogConfig{});
    else
      modal::confirm(h.context(), mk(h.root(), 0), open, "Apply?", "Message.",
                     "Apply", "Cancel");
    h.layout_only();
    auto *panel = h.find("modal");
    auto *title = h.find("modal_title");
    auto *body = h.find("dialog_message");
    auto *neutral = h.find("dialog_action_neutral");
    auto *primary = h.find("dialog_action_primary");
    CHECK(panel && title && body && neutral && primary);
    if (!panel || !title || !body || !neutral || !primary) return;
    seen.push_back({panel->rect(), title->rect(), body->rect(),
                    neutral->rect(), primary->rect()});
  }
  CHECK(seen.size() == 2);
  const Rectangle a[] = {seen[0].panel, seen[0].title, seen[0].body,
                         seen[0].neutral, seen[0].primary};
  const Rectangle b[] = {seen[1].panel, seen[1].title, seen[1].body,
                         seen[1].neutral, seen[1].primary};
  for (int i = 0; i < 5; i++) {
    CHECK(a[i].x == b[i].x && a[i].y == b[i].y);
    CHECK(a[i].width == b[i].width && a[i].height == b[i].height);
  }
  // The preset's own default size, resolved at 800x600: h720(540) by
  // h720(280), centred. A config that quietly became the new default would
  // move these.
  CHECK_APPROX(seen[0].panel.width, 450.f);
  CHECK_APPROX(seen[0].panel.height, 280.f * 600.f / 720.f);
  CHECK_APPROX(seen[0].panel.x, 175.f);
}

TEST(configured_confirm_keeps_centring_padding_border_and_panel) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  const Color ink{28, 24, 20, 255};
  const Color edge{216, 164, 65, 255};
  auto result = modal::confirm(
      h.context(), mk(h.root(), 0), open, "Delete?", "Gone for good.",
      "Delete harbour", "Keep it",
      DialogConfig{}
          .with_size(pixels(620), pixels(296))
          .with_padding(Padding::all(pixels(32)))
          .with_border(edge, pixels(3))
          .with_panel_config(ComponentConfig{}
                                 .with_custom_background(ink)
                                 .with_corner_radius(6)
                                 // The dialog-level border wins over this one.
                                 .with_border(Color{1, 2, 3, 255}, 9.f)
                                 .with_padding(Padding::all(pixels(4)))));
  h.layout_only();
  auto *panel = h.find("modal");
  auto *header = h.find("modal_header");
  CHECK(panel && header);
  if (!panel || !header) return;
  CHECK_APPROX(panel->rect().width, 620.f);
  CHECK_APPROX(panel->rect().height, 296.f);
  CHECK_APPROX(panel->rect().x, 90.f);   // still centred at 800 wide
  CHECK_APPROX(panel->rect().y, 152.f);
  CHECK_APPROX(header->rect().x, panel->rect().x + 32.f);
  CHECK_APPROX(header->rect().y, panel->rect().y + 32.f);
  CHECK(same(result.ent().get<HasColor>().color(), ink));
  CHECK(result.ent().has<HasBorder>());
  const auto &border = result.ent().get<HasBorder>().border;
  CHECK(same(border.top.color, edge));
  CHECK_APPROX(border.top.thickness.value, 3.f);
  CHECK_APPROX(result.ent().get<HasRoundedCorners>().radius_px.value_or(-1.f), 6.f);
}

TEST(without_border_removes_the_default_edge) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  auto result = modal::info(h.context(), mk(h.root(), 0), open, "Saved",
                            "The harbour is on disk.",
                            DialogConfig{}.without_border());
  h.layout_only();
  // HasBorder may still be attached; what matters is that no side draws.
  CHECK(!result.ent().has<HasBorder>() ||
        !result.ent().get<HasBorder>().border.has_border());
  CHECK(h.find("dialog_action_primary") != nullptr);
}

TEST(dialog_font_reaches_every_text_part_without_flattening_sizes) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  modal::confirm(h.context(), mk(h.root(), 0), open, "Apply?", "Message.",
                 "Apply", "Cancel",
                 DialogConfig{}
                     .with_font("narrow")
                     .with_show_close_button(true)
                     // A part's own font wins over the dialog's.
                     .with_body_config(ComponentConfig{}.with_font(
                         "serif", h720(18.f))));
  h.layout_only();
  auto *title = h.find("modal_title");
  auto *body = h.find("dialog_message");
  auto *close = h.find("modal_close");
  auto *primary = h.find("dialog_action_primary");
  auto *neutral = h.find("dialog_action_neutral");
  CHECK(title && body && close && primary && neutral);
  if (!title || !body || !close || !primary || !neutral) return;
  CHECK(title->font_name == "narrow");
  CHECK(close->font_name == "narrow");
  CHECK(primary->font_name == "narrow");
  CHECK(neutral->font_name == "narrow");
  CHECK(body->font_name == "serif");
  // Title stays a step above the buttons; the font name didn't resize anyone.
  auto size_of = [](const UIComponent *c) {
    return c->font_size.dim == Dim::ScreenPercent ? c->font_size.value * 600.f
                                                  : c->font_size.value;
  };
  CHECK(size_of(title) > size_of(primary));
  CHECK_APPROX(size_of(primary), 16.f * 600.f / 720.f);
}

TEST(parts_size_and_recolour_and_emphasis_merges_over_actions) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  const Color danger{164, 52, 38, 255};
  const Color shared{54, 48, 40, 255};
  modal::confirm_danger(
      h.context(), mk(h.root(), 0), open, "Delete?", "Gone.",
      DialogConfig{}
          .with_size(pixels(620), pixels(300))
          .with_header_config(
              ComponentConfig{}.with_size({percent(1.f), pixels(48)}))
          .with_title_config(ComponentConfig{}.with_font_size(pixels(32)))
          .with_body_config(ComponentConfig{}
                                .with_size({percent(1.f), pixels(84)})
                                .with_font_size(pixels(20)))
          .with_action_config(ComponentConfig{}
                                  .with_size({pixels(170), pixels(50)})
                                  .with_custom_background(shared))
          .with_danger_action_config(
              ComponentConfig{}.with_custom_background(danger)));
  h.layout_only();
  auto *header = h.find("modal_header");
  auto *title = h.find("modal_title");
  auto *body = h.find("dialog_message");
  auto *neutral = h.find("dialog_action_neutral");
  auto *danger_cmp = h.find("dialog_action_danger");
  CHECK(header && title && body && neutral && danger_cmp);
  if (!header || !title || !body || !neutral || !danger_cmp) return;
  CHECK_APPROX(header->rect().height, 48.f);
  CHECK_APPROX(title->font_size.value, 32.f);
  CHECK_APPROX(body->rect().height, 84.f);
  CHECK_APPROX(body->font_size.value, 20.f);
  // Both actions take the shared size; only the destructive one takes the
  // danger colour, because emphasis merges over the shared config.
  CHECK_APPROX(neutral->rect().width, 170.f);
  CHECK_APPROX(danger_cmp->rect().width, 170.f);
  CHECK_APPROX(danger_cmp->rect().height, 50.f);
  CHECK(same(find_ent(h, "dialog_action_neutral")->get<HasColor>().color(), shared));
  CHECK(same(find_ent(h, "dialog_action_danger")->get<HasColor>().color(), danger));
  // Short overload: default labels survive a config in their place.
  CHECK(label_of(find_ent(h, "dialog_action_danger")) == "Delete");
  CHECK(label_of(find_ent(h, "dialog_action_neutral")) == "Cancel");
}

TEST(left_aligned_flush_actions_are_sayable) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  modal::confirm(h.context(), mk(h.root(), 0), open, "Apply?", "Message.",
                 "Apply", "Cancel",
                 DialogConfig{}
                     .with_size(pixels(500), pixels(260))
                     .with_padding(Padding::all(pixels(20)))
                     .with_actions_justify(JustifyContent::FlexStart)
                     .with_action_gap(pixels(0))
                     .with_actions_config(ComponentConfig{}.with_padding(
                         Padding::all(pixels(0)))));
  h.layout_only();
  auto *panel = h.find("modal");
  auto *neutral = h.find("dialog_action_neutral");
  auto *primary = h.find("dialog_action_primary");
  CHECK(panel && neutral && primary);
  if (!panel || !neutral || !primary) return;
  CHECK_APPROX(neutral->rect().x, panel->rect().x + 20.f);
  CHECK_APPROX(primary->rect().x, neutral->rect().x + neutral->rect().width);
}

TEST(part_configs_cannot_rename_relabel_or_move_parts_off_the_layer) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  const auto hostile = ComponentConfig{}
                           .with_label("hijacked")
                           .with_debug_name("hijacked")
                           .with_render_layer(3)
                           .with_overlay(7);
  modal::confirm(h.context(), mk(h.root(), 0), open, "Apply?", "Message.",
                 "Apply", "Cancel",
                 DialogConfig{}
                     .with_size(pixels(500), pixels(260))
                     .with_panel_config(ComponentConfig{hostile}.with_size(
                         {pixels(90), pixels(90)}))
                     .with_title_config(hostile)
                     .with_body_config(hostile)
                     .with_action_config(hostile));
  h.layout_only();
  CHECK(find_ent(h, "hijacked") == nullptr);
  auto *panel = h.find("modal");
  CHECK(panel != nullptr);
  if (!panel) return;
  CHECK_APPROX(panel->rect().width, 500.f);  // with_size owns the panel
  CHECK(panel->render_layer == 1000);
  for (const char *name : {"modal_header", "modal_title", "dialog_message",
                           "dialog_buttons", "dialog_action_neutral",
                           "dialog_action_primary"}) {
    auto *c = h.find(name);
    CHECK(c != nullptr);
    if (c) CHECK(c->render_layer == 1000);
  }
  CHECK(label_of(find_ent(h, "modal_title")) == "Apply?");
  CHECK(label_of(find_ent(h, "dialog_message")) == "Message.");
  CHECK(label_of(find_ent(h, "dialog_action_primary")) == "Apply");
}

TEST(modal_children_inherit_the_layer_without_repeating_it) {
  // Item 5 of the todo asks for this; it already happens in
  // apply_render_layer (max of child and parent), so this pins it rather
  // than building it again. A child that asks for a lower layer than its
  // modal doesn't get one, and a grandchild inherits through its parent.
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  auto panel = afterhours::modal(h.context(), mk(h.root(), 0), open,
                                 ModalConfig{}.with_show_close_button(false));
  auto plain = div(h.context(), mk(panel.ent(), 1),
                   ComponentConfig{}.with_label("plain").with_size({pixels(80), pixels(20)}));
  auto lower = div(h.context(), mk(panel.ent(), 2),
                   ComponentConfig{}.with_label("lower").with_size({pixels(80), pixels(20)}).with_render_layer(5));
  auto grandchild = div(h.context(), mk(plain.ent(), 0),
                        ComponentConfig{}.with_label("deep").with_size({pixels(60), pixels(16)}));
  auto higher = div(h.context(), mk(panel.ent(), 3),
                    ComponentConfig{}.with_label("hi").with_size({pixels(80), pixels(20)}).with_render_layer(1200));
  h.layout_only();
  CHECK(panel.cmp().render_layer == 1000);
  CHECK(plain.cmp().render_layer == 1000);
  CHECK(lower.cmp().render_layer == 1000);
  CHECK(grandchild.cmp().render_layer == 1000);
  CHECK(higher.cmp().render_layer == 1200);
}

TEST(every_preset_takes_a_config) {
  {
    ImmTestHarness h;
    ensure_modal_singleton();
    bool open = true;
    modal::fyi(h.context(), mk(h.root(), 0), open, "Unsaved", "Keep them?",
               "Save", "Discard", "Review",
               DialogConfig{}
                   .with_size(pixels(640), pixels(280))
                   .with_tertiary_action_config(ComponentConfig{}
                       .with_custom_background(Color{10, 90, 60, 255})));
    h.layout_only();
    auto *tertiary = find_ent(h, "dialog_action_tertiary");
    CHECK(tertiary != nullptr);
    if (tertiary)
      CHECK(same(tertiary->get<HasColor>().color(), Color{10, 90, 60, 255}));
    CHECK_APPROX(h.find("modal")->rect().width, 640.f);
  }
  {
    ImmTestHarness h;
    ensure_modal_singleton();
    bool open = true;
    std::string value = "Harbour";
    modal::prompt(h.context(), mk(h.root(), 0), open, value, "Rename",
                  "What should it be called?",
                  DialogConfig{}
                      .with_size(pixels(560), pixels(300))
                      .with_font("narrow")
                      .with_input_config(ComponentConfig{}
                          .with_size({expand(), pixels(52)})
                          .with_placeholder("Harbour name")
                          .with_custom_background(Color{12, 14, 18, 255})));
    h.layout_only();
    auto *input = h.find("dialog_input");
    auto *body = h.find("dialog_message");
    CHECK(input != nullptr);
    CHECK(body != nullptr);
    if (input && body) {
      CHECK_APPROX(input->rect().height, 52.f);
      CHECK(input->font_name == "narrow");
      CHECK(body->font_name == "narrow");
      CHECK(input->render_layer == 1000);
      // The field stays inside the panel it was sized against.
      auto *panel = h.find("modal");
      CHECK(input->rect().x + input->rect().width <=
            panel->rect().x + panel->rect().width + 1.f);
    }
    CHECK(value == "Harbour");
  }
  {
    ImmTestHarness h;
    ensure_modal_singleton();
    bool open = true;
    modal::info(h.context(), mk(h.root(), 0), open, "Saved", "On disk.",
                DialogConfig{}.with_width(pixels(360)));
    h.layout_only();
    // Width alone: the preset's default height stands.
    CHECK_APPROX(h.find("modal")->rect().width, 360.f);
    CHECK_APPROX(h.find("modal")->rect().height, 280.f * 600.f / 720.f);
  }
}

TEST(configured_dialog_is_still_a_modal) {
  ImmTestHarness h;
  ensure_modal_singleton();
  EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
      h.context_entity());
  modal::ModalCloseWatcherSystem<ui_test::TestInputAction> watcher;
  auto trigger = button(h.context(), mk(h.root(), 9),
                        ComponentConfig{}.with_label("Open"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  const auto config = DialogConfig{}
                          .with_size(pixels(500), pixels(260))
                          .with_anchor(ModalAnchor::Bottom)
                          .with_backdrop_color(Color{8, 6, 4, 170});
  auto emit = [&] {
    return modal::confirm(h.context(), mk(h.root(), 0), open, "Apply?",
                          "Message.", "Apply", "Cancel", config);
  };
  auto panel = emit();
  h.layout_only();
  watcher.once(0);
  CHECK(modal::top_modal() == panel.ent().id);
  CHECK(!h.context().is_input_allowed(trigger.ent().id));
  CHECK(h.context().is_input_allowed(panel.ent().id));
  CHECK_APPROX(panel.cmp().rect().y + panel.cmp().rect().height, 600.f);
  auto *backdrop = find_ent(h, "modal_backdrop");
  CHECK(backdrop != nullptr);
  if (backdrop)
    CHECK(same(backdrop->get<HasColor>().color(), Color{8, 6, 4, 170}));
  // Escape still cancels through the watcher, and focus goes back.
  h.context().last_action = ui_test::TestInputAction::MenuBack;
  watcher.once(0);
  CHECK(panel.ent().get<modal::Modal>().pending_close);
  h.begin_frame();
  auto closed = emit();
  h.layout_only();
  CHECK(!open);
  CHECK(closed.cancelled());
  CHECK(modal::detail::get_modal_root().modal_stack.empty());
  CHECK(h.context().is_input_allowed(trigger.ent().id));
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<ui_test::TestInputAction>>());
}

TEST(light_dismiss_is_the_callers_to_ask_for) {
  for (bool any : {false, true}) {
    ImmTestHarness h;
    ensure_modal_singleton();
    bool open = true;
    auto config = DialogConfig{};
    if (any) config.with_closed_by(ClosedBy::Any);
    auto panel = modal::confirm(h.context(), mk(h.root(), 0), open, "Apply?",
                                "Message.", "Apply", "Cancel", config);
    h.layout_only();
    CHECK(panel.ent().get<modal::Modal>().closed_by ==
          (any ? ClosedBy::Any : ClosedBy::CloseRequest));
  }
}

TEST(bare_modal_parts_work_outside_the_dialogs) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  auto panel = afterhours::modal(
      h.context(), mk(h.root(), 0), open,
      ModalConfig{}
          .with_size(pixels(420), pixels(240))
          .with_title("Settings")
          .with_font("narrow")
          .with_panel_overrides(ComponentConfig{}
                                    .with_custom_background(Color{20, 22, 30, 255})
                                    .with_padding(Padding::all(pixels(12))))
          .with_title_config(ComponentConfig{}.with_font_size(pixels(28))));
  h.layout_only();
  CHECK_APPROX(panel.cmp().rect().x, 190.f);
  CHECK(same(panel.ent().get<HasColor>().color(), Color{20, 22, 30, 255}));
  auto *title = h.find("modal_title");
  CHECK(title != nullptr);
  if (title) {
    CHECK(title->font_name == "narrow");
    CHECK_APPROX(title->font_size.value, 28.f);
    CHECK_APPROX(h.find("modal_header")->rect().x, panel.cmp().rect().x + 12.f);
  }
}

TEST(stacked_dialogs_take_a_debug_name_prefix) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool a = true, b = true;
  modal::confirm(h.context(), mk(h.root(), 0), a, "First?", "One.",
                 DialogConfig{}.with_debug_name_prefix("first"));
  modal::confirm(h.context(), mk(h.root(), 1), b, "Second?", "Two.",
                 DialogConfig{}.with_debug_name_prefix("second"));
  h.layout_only();
  for (const char *n : {"first/modal", "first/modal_backdrop",
                        "first/modal_title", "first/dialog_message",
                        "first/dialog_action_primary", "second/modal",
                        "second/modal_title", "second/dialog_buttons"})
    CHECK(h.find(n) != nullptr);
  CHECK(h.find("modal_title") == nullptr);
  // The stack still layers them, prefix or not.
  CHECK(h.find("second/modal")->render_layer >
        h.find("first/modal")->render_layer);
}

TEST(custom_modal_content_inherits_the_modals_face) {
  ImmTestHarness h;
  ensure_modal_singleton();
  auto &defaults = UIStylingDefaults::get();
  const std::string saved_font = defaults.default_font_name;
  defaults.default_font_name = "app";
  bool open = true;
  std::string value = "Harbour";
  auto build = [&](bool named) {
    h.begin_frame();
    div(h.context(), mk(h.root(), 8),
        ComponentConfig{}
            .with_label("Outside")
            .with_size(ComponentSize{pixels(160), pixels(32)})
            .with_debug_name("outside_label"));
    ModalConfig config;
    config.with_size(pixels(460), pixels(320)).with_title("Settings");
    if (named) config.with_font("narrow");
    auto panel = afterhours::modal(h.context(), mk(h.root(), 0), open, config);
    auto body = div(h.context(), mk(panel.ent(), 10),
                    ComponentConfig{}
                        .with_size(ComponentSize{percent(1.f), children()})
                        .with_flex_direction(FlexDirection::Column)
                        .with_transparent_bg()
                        .with_debug_name("custom_body"));
    div(h.context(), mk(body.ent(), 0),
        ComponentConfig{}
            .with_label("Custom content")
            .with_size(ComponentSize{pixels(300), pixels(34)})
            .with_font_size(pixels(22))
            .with_debug_name("custom_label"));
    button(h.context(), mk(body.ent(), 1),
           ComponentConfig{}
               .with_label("Apply")
               .with_size(ComponentSize{pixels(140), pixels(42)})
               .with_debug_name("custom_button"));
    imm::text_input(h.context(), mk(body.ent(), 2), value,
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(300), pixels(44)})
                        .with_debug_name("custom_field"));
    div(h.context(), mk(body.ent(), 3),
        ComponentConfig{}
            .with_label("Explicit app face")
            .with_size(ComponentSize{pixels(300), pixels(34)})
            .with_font("app", pixels(20))
            .with_debug_name("explicit_label"));
    h.layout_only();
    return panel.ent().id;
  };

  build(true);
  CHECK(h.find("modal")->font_name == "narrow");
  CHECK(h.find("custom_label")->font_name == "narrow");
  // The size was the caller's and stays it: a face is not a type scale.
  CHECK_APPROX(h.find("custom_label")->font_size.value, 22.f);
  CHECK(h.find("custom_button")->font_name == "narrow");
  CHECK(h.find("custom_field")->font_name == "narrow");
  CHECK(h.find("text_input_field")->font_name == "narrow");
  // Naming the app default on purpose is a choice, not an absence.
  CHECK(h.find("explicit_label")->font_name == "app");
  CHECK(h.find("outside_label")->font_name == "app");

  build(false);
  CHECK(h.find("custom_label")->font_name == "app");
  defaults.default_font_name = saved_font;
}

TEST(render_custom_modal_content_in_the_modals_face) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  h.begin_frame();
  div(h.context(), mk(h.root(), 8),
      ComponentConfig{}
          .with_label("The app face, outside the modal")
          .with_size(ComponentSize{pixels(520), pixels(36)})
          .with_absolute_position(44, 34)
          .with_custom_text_color(Color{222, 228, 240, 255})
          .with_font_size(pixels(24))
          .with_debug_name("shot_outside"));
  auto panel = afterhours::modal(
      h.context(), mk(h.root(), 0), open,
      ModalConfig{}
          .with_size(pixels(520), pixels(300))
          .with_title("Harbour settings")
          .with_font("narrow")
          .with_panel_overrides(ComponentConfig{}
                                    .with_custom_background(Color{29, 35, 49, 255})
                                    .with_custom_text_color(Color{240, 244, 252, 255})));
  auto body = div(h.context(), mk(panel.ent(), 10),
                  ComponentConfig{}
                      .with_size(ComponentSize{percent(1.f), children()})
                      .with_flex_direction(FlexDirection::Column)
                      .with_gap(pixels(16))
                      .with_transparent_bg());
  div(h.context(), mk(body.ent(), 0),
      ComponentConfig{}
          .with_label("Custom content built after the modal call, "
                      "in the modal's narrow face.")
          .with_size(ComponentSize{pixels(440), pixels(72)})
          .with_transparent_bg()
          .with_custom_text_color(Color{222, 228, 240, 255})
          .with_font_size(pixels(25))
          .with_text_overflow(TextOverflow::Wrap)
          .with_debug_name("shot_custom"));
  button(h.context(), mk(body.ent(), 1),
         ComponentConfig{}
             .with_label("Save harbour")
             .with_size(ComponentSize{pixels(180), pixels(48)})
             .with_debug_name("shot_button"));
  h.layout_only();
  CHECK(h.find("shot_custom")->font_name == "narrow");
  CHECK(h.find("shot_button")->font_name == "narrow");

  FontManager fonts;
  const auto fixtures = std::filesystem::path(AFTERHOURS_TEST_FIXTURES);
  fonts.load_font(UIComponent::DEFAULT_FONT,
                  load_font_from_file(
                      (fixtures / "AtkinsonHyperlegible-Regular.ttf").c_str()));
  fonts.load_font(UIComponent::UNSET_FONT,
                  load_font_from_file(
                      (fixtures / "AtkinsonHyperlegible-Regular.ttf").c_str()));
  fonts.load_font("narrow", load_font_from_file(
                                (fixtures / "ArchivoNarrow-Regular.ttf").c_str()));
  graphics::begin_frame();
  graphics::clear_background(Color{15, 18, 25, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png) return;
  std::filesystem::create_directories("/tmp/ah-wm-ui-shots");
  const std::filesystem::path out =
      "/tmp/ah-wm-ui-shots/wm-modal-font-inherit.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);
}

static void check_both_renderers(bool batched) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  const Color ink{28, 24, 20, 255};
  const Color danger{164, 52, 38, 255};
  const Color edge{216, 164, 65, 255};
  h.begin_frame();
  modal::confirm_danger(
      h.context(), mk(h.root(), 0), open, "Delete?", "Gone for good.",
      "Delete", "Cancel",
      DialogConfig{}
          .with_size(pixels(520), pixels(280))
          .with_border(edge, pixels(3))
          .with_panel_config(ComponentConfig{}.with_custom_background(ink))
          .with_danger_action_config(
              ComponentConfig{}.with_custom_background(danger)));
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture) return;
  // Real pixels, counted rather than sampled at a guessed point: the panel
  // is a large fill, the danger button a smaller one, the border a thin
  // ring. A part config that never reached a renderer leaves one of these
  // at zero, which is the failure worth catching.
  auto pixels_of = [&](Color c) {
    long n = 0;
    for (size_t i = 0; i + 3 < capture->pixels.size(); i += 4)
      if (capture->pixels[i] == c.r && capture->pixels[i + 1] == c.g &&
          capture->pixels[i + 2] == c.b)
        n++;
    return n;
  };
  CHECK(pixels_of(ink) > 20000);
  CHECK(pixels_of(danger) > 500);
  CHECK(pixels_of(edge) > 200);
}
TEST(immediate_renderer_draws_the_configured_dialog) { check_both_renderers(false); }
TEST(batched_renderer_draws_the_configured_dialog) { check_both_renderers(true); }

// WP-J13b, the half #856 didn't cover. DialogConfig already sizes the
// prompt; what it couldn't say is that the field holds more than one line,
// which is the whole ask for a word processor's note or comment prompt.
static int count_named(ImmTestHarness &h, const std::string &name) {
  int n = 0;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      n++;
  return n;
}
static void prompt_frames(ImmTestHarness &h,
                          const std::function<void()> &emit, int frames = 3) {
  // The text area wraps from the previous frame's computed width, so one
  // frame would test the estimate rather than the layout.
  for (int i = 0; i < frames; i++) {
    h.begin_frame();
    emit();
    h.layout_only();
  }
}

TEST(prompt_without_multiline_is_todays_single_line) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  std::string value = "Harbour";
  prompt_frames(h, [&] {
    modal::prompt(h.context(), mk(h.root(), 0), open, value, "Rename",
                  "What should it be called?");
  });
  auto *panel = h.find("modal");
  auto *input = h.find("dialog_input");
  auto *ent = find_ent(h, "dialog_input");
  CHECK(panel && input && ent);
  if (!panel || !input || !ent) return;
  CHECK_APPROX(panel->rect().width, 540.f * 600.f / 720.f);
  CHECK_APPROX(panel->rect().height, 300.f * 600.f / 720.f);
  CHECK_APPROX(input->rect().height, 40.f * 600.f / 720.f);
  // One state either way, so the shape is runtime, not a component type.
  CHECK(ent->has<text_input::HasTextInputState>() &&
        !ent->get<text_input::HasTextInputState>().multiline);
  CHECK(count_named(h, "text_area_line") == 0);
}

TEST(multiline_prompt_grows_the_dialog_and_holds_its_lines) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  std::string value = "First line of the note\nSecond line\nThird line";
  prompt_frames(h, [&] {
    modal::prompt(h.context(), mk(h.root(), 0), open, value, "Add a note",
                  "Notes stay with the document.",
                  DialogConfig{}.with_multiline_input(4));
  });
  auto *panel = h.find("modal");
  auto *input = h.find("dialog_input");
  auto *buttons = h.find("dialog_buttons");
  auto *ent = find_ent(h, "dialog_input");
  CHECK(panel && input && buttons && ent);
  if (!panel || !input || !buttons || !ent) return;
  CHECK(ent->has<text_input::HasTextAreaState>() &&
        ent->get<text_input::HasTextAreaState>().multiline);
  // 8 + 4*22 in h720, resolved at 600, and the dialog grew by the extra.
  CHECK_APPROX(input->rect().height, 96.f * 600.f / 720.f);
  CHECK_APPROX(panel->rect().height, 356.f * 600.f / 720.f);
  CHECK(count_named(h, "text_area_line") >= 3);
  CHECK(input->render_layer == 1000);
  // Nothing escapes the panel, and the actions sit below the field.
  CHECK(buttons->rect().y >= input->rect().y + input->rect().height - 1.f);
  CHECK(buttons->rect().y + buttons->rect().height <=
        panel->rect().y + panel->rect().height + 1.f);
  CHECK(input->rect().x + input->rect().width <=
        panel->rect().x + panel->rect().width + 1.f);
  CHECK(value.find("Third line") != std::string::npos);
}

TEST(multiline_prompt_takes_the_size_and_field_the_caller_named) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  std::string value =
      "A longer note that wraps inside the field instead of running past "
      "its right edge, line after line after line.";
  prompt_frames(h, [&] {
    modal::prompt(h.context(), mk(h.root(), 0), open, value, "Notes",
                  "Document notes.",
                  DialogConfig{}
                      .with_size(pixels(420), pixels(460))
                      .with_multiline_input(6)
                      .with_input_config(ComponentConfig{}
                          // Contradictory on purpose: multiline wins.
                          .with_single_line()
                          .with_max_lines(12)
                          .with_placeholder("Write something")));
  });
  auto *panel = h.find("modal");
  auto *ent = find_ent(h, "dialog_input");
  CHECK(panel && ent);
  if (!panel || !ent) return;
  CHECK_APPROX(panel->rect().width, 420.f);  // #856's size, untouched
  CHECK_APPROX(panel->rect().height, 460.f);
  CHECK(ent->has<text_input::HasTextAreaState>() &&
        ent->get<text_input::HasTextAreaState>().multiline);
  const auto &state = ent->get<text_input::HasTextAreaState>();
  CHECK(!state.area_config.single_line);
  CHECK(state.area_config.max_lines == 12);
  CHECK(count_named(h, "text_area_line") > 1); // it wrapped
}

TEST(enter_breaks_a_line_in_a_multiline_prompt) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool open = true;
  std::string value = "abcd";
  const auto emit = [&] {
    modal::prompt(h.context(), mk(h.root(), 0), open, value, "Note", "",
                  DialogConfig{}.with_multiline_input(3));
  };
  prompt_frames(h, emit);
  auto *field = h.find("text_area_field");
  auto *ent = find_ent(h, "dialog_input");
  CHECK(field && ent);
  if (!field || !ent) return;
  h.context().focus_id = field->id;
  ent->get<text_input::HasTextAreaState>().cursor_position = 2;
  h.context().last_action = ui_test::TestInputAction::WidgetPress;
  h.begin_frame();
  emit();
  h.layout_only();
  // The newline landed in the caller's string and the dialog stayed open:
  // Enter is editing here, not confirming.
  CHECK(value == "ab\ncd");
  CHECK(open);
}

TEST(multiline_prompt_screenshot) {
  ImmTestHarness h;
  ensure_modal_singleton();
  bool small_open = true;
  bool large_open = true;
  std::string small = "Tighten the opening.\nKeep the harbour image.";
  std::string large =
      "The second chapter needs a slower start, so the reveal can land "
      "without the summary giving it away.\n\n"
      "Check the dates against the logbook, and ask whether the winter "
      "crossing belongs here or at the end.";
  prompt_frames(h, [&] {
    modal::prompt(h.context(), mk(h.root(), 0), small_open, small,
                  "Add a note", "A note on this paragraph.",
                  DialogConfig{}
                      .with_size(pixels(352), pixels(272))
                      .with_anchor(ModalAnchor::Left)
                      .with_backdrop_color(Color{24, 28, 38, 255})
                      .with_multiline_input(3));
    modal::prompt(h.context(), mk(h.root(), 1), large_open, large,
                  "Document notes", "Notes stay with the document.",
                  DialogConfig{}
                      .with_size(pixels(432), pixels(372))
                      .with_anchor(ModalAnchor::Right)
                      .with_backdrop_color(Color{0, 0, 0, 0})
                      .with_multiline_input(8));
  });
  CHECK(count_named(h, "dialog_input") == 2);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{24, 28, 38, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png) return;
  const std::filesystem::path out = "/tmp/wordproc-wp-j13b-multiline-prompt.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);
}


int main() {
  // modal.h pulls in the text input, so this suite is a raylib one like
  // dialog_test; headless, and the layout cases never touch the GPU.
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("dialog config");
  graphics::shutdown();
  return result;
}

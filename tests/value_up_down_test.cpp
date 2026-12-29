#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/utilities.h>

#include <cstdio>
#include <filesystem>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

enum struct ValueAction {
  None,
  WidgetMod,
  WidgetNext,
  WidgetBack,
  WidgetPress,
  WidgetUp,
  WidgetDown,
  WidgetLeft,
  WidgetRight,
  ValueUp,
  ValueDown,
  TextBackspace,
  TextDelete,
  TextHome,
  TextEnd,
  TextSelectAll,
  TextCopy,
  TextCut,
  TextPaste,
  TextUndo,
  TextRedo,
  TextSelectLeft,
  TextSelectRight,
  TextWordLeft,
  TextWordRight,
  TextDeleteWordBack,
  TextDeleteWordForward,
  MenuBack,
};

enum struct HalfAction {
  None,
  WidgetUp,
  WidgetDown,
  ValueUp,
};

const Color PANEL{28, 35, 52, 255};
const Color ROW{48, 61, 88, 255};
const Color CHOSEN{20, 105, 105, 255};
const Color INK{238, 243, 255, 255};
const Color MUTED{160, 173, 199, 255};

std::vector<std::string> &log_lines() {
  static std::vector<std::string> lines;
  return lines;
}
void capture_log(const char *level, const char *message) {
  log_lines().push_back(std::string(level) + " " + message);
}

struct ValueHarness {
  ImmTestHarness h;
  Entity *ctx_entity = nullptr;
  UIContext<ValueAction> *ctx = nullptr;
  ValueHarness() {
    ctx_entity = &h.coll.createEntity();
    ctx = &ctx_entity->addComponent<UIContext<ValueAction>>();
    ctx->screen_width = 800;
    ctx->screen_height = 600;
  }
  UIContext<ValueAction> &context() { return *ctx; }
};

ComponentConfig row_config(const std::string &label, Color bg = ROW) {
  return ComponentConfig{}
      .with_label(label)
      .with_size({pixels(260), pixels(50)})
      .with_margin(Margin{.bottom = pixels(10)})
      .with_text_inset(14.f, 0.f)
      .with_custom_background(bg)
      .with_custom_text_color(INK)
      .with_auto_text_color(false)
      .with_font_size(20.f)
      .with_alignment(TextAlignment::Left)
      .with_skip_grid_snap(true);
}

ComponentConfig panel_config(float x, float y, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_padding(Padding::all(pixels(20)))
      .with_custom_background(PANEL)
      .with_skip_grid_snap(true);
}

template <typename Ctx>
void heading(Ctx &ctx, Entity &parent, int slot, const std::string &text) {
  div(ctx, mk(parent, slot),
      ComponentConfig{}
          .with_label(text)
          .with_size({pixels(270), pixels(34)})
          .with_margin(Margin{.bottom = pixels(12)})
          .with_custom_background(PANEL)
          .with_custom_text_color(MUTED)
          .with_auto_text_color(false)
          .with_font_size(18.f)
          .with_alignment(TextAlignment::Left)
          .with_skip_tabbing(true)
          .with_skip_grid_snap(true));
}

struct Scene {
  EntityID tray_id, stepper, after;
  int volume = 5;
};

template <typename Ctx>
void build_scene(Ctx &ctx, ImmTestHarness &h, Scene &s) {
  h.begin_frame();
  auto list = tray(ctx, mk(h.root(), 0),
                   panel_config(60, 110, 320, 340)
                       .with_flex_direction(FlexDirection::Column));
  s.tray_id = list.ent().id;
  const int chosen = list.ent().template get<HasTray>().selection_index;
  heading(ctx, list.ent(), 0, "DIFFICULTY  -  Up / Down");
  const char *labels[] = {"Relaxed", "Broadcast", "Live"};
  for (int i = 0; i < 3; ++i)
    button(ctx, mk(list.ent(), i + 1),
           row_config(labels[i], i == chosen ? CHOSEN : ROW));
  auto panel = div(ctx, mk(h.root(), 1), panel_config(430, 110, 320, 340));
  heading(ctx, panel.ent(), 0, "VOLUME  -  Page Up / Down");
  s.stepper =
      integer_stepper(
          ctx, mk(panel.ent(), 1), s.volume, 0, 10,
          ComponentConfig{}
              .with_size({pixels(270), pixels(58)})
              .with_custom_background(ROW)
              .with_custom_text_color(INK)
              .with_auto_text_color(false)
              .with_font_size(22.f)
              .with_debug_name("volume")
              .with_skip_grid_snap(true))
          .ent()
          .id;
  div(ctx, mk(panel.ent(), 2),
      ComponentConfig{}
          .with_label("Down moved the tray to\nBroadcast. Page Up then\n"
                      "raised only the volume.")
          .with_size({pixels(270), pixels(110)})
          .with_margin(Margin{.top = pixels(24)})
          .with_custom_background(PANEL)
          .with_custom_text_color(INK)
          .with_auto_text_color(false)
          .with_font_size(19.f)
          .with_alignment(TextAlignment::Left)
          .with_skip_tabbing(true)
          .with_skip_grid_snap(true));
  s.after = button(ctx, mk(h.root(), 2),
                   row_config("Apply")
                       .with_size({pixels(120), pixels(44)})
                       .with_margin(Margin::all(pixels(0)))
                       .with_absolute_position(630, 42))
                .ent()
                .id;
  h.layout_only();
}

std::vector<Entity *> ui_entities(ImmTestHarness &h) {
  std::vector<Entity *> out;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>())
      out.push_back(e.get());
  return out;
}

// The post-layout order for the systems in play here: tabbing first, then the
// tray, then left/right, then value.
template <typename Ctx> void frame_pass(Ctx &ctx, ImmTestHarness &h) {
  using Action = typename Ctx::value_type;
  ctx.focus_order = ctx.build_tab_order();
  for (EntityID id : ctx.focus_order)
    ctx.focused_ids.insert(id);
  HandleTabbing<Action> tabbing;
  tabbing.context = &ctx;
  HandleTrayNavigation<Action> trays;
  trays.context = &ctx;
  HandleLeftRight<Action> left_right;
  left_right.context = &ctx;
  HandleValueInput<Action> values;
  values.context = &ctx;
  for (Entity *e : ui_entities(h))
    tabbing.for_each_with(*e, e->get<UIComponent>(), 0.016f);
  for (Entity *e : ui_entities(h))
    if (e->has<HasTray>())
      trays.for_each_with(*e, e->get<UIComponent>(), e->get<HasTray>(),
                          0.016f);
  for (Entity *e : ui_entities(h))
    if (e->has<HasLeftRightListener>())
      left_right.for_each_with(*e, e->get<UIComponent>(),
                               e->get<HasLeftRightListener>(), 0.016f);
  if (values.should_iterate())
    for (Entity *e : ui_entities(h))
      if (e->has<HasValueListener>())
        values.for_each_with(*e, e->get<UIComponent>(),
                             e->get<HasValueListener>(), 0.016f);
}

template <typename Ctx>
void press(Ctx &ctx, ImmTestHarness &h, typename Ctx::value_type action) {
  ctx.focus_source = FocusSource::Grab;
  ctx.mouse.moved_this_frame = false;
  ctx.last_action = action;
  frame_pass(ctx, h);
  ctx.last_action = Ctx::value_type::None;
}

int selection(Scene &s) {
  return UICollectionHolder::getEntityForID(s.tray_id)
      .asE()
      .get<HasTray>()
      .selection_index;
}

} // namespace

TEST(value_keys_adjust_the_stepper_and_arrows_keep_the_tray) {
  ValueHarness v;
  auto &ctx = v.context();
  Scene s;
  build_scene(ctx, v.h, s);
  ctx.set_focus(s.tray_id);

  press(ctx, v.h, ValueAction::WidgetDown);
  CHECK(selection(s) == 1);
  CHECK(s.volume == 5);
  press(ctx, v.h, ValueAction::ValueUp);
  CHECK(selection(s) == 1);
  CHECK(ctx.has_focus(s.tray_id));

  press(ctx, v.h, ValueAction::WidgetNext);
  CHECK(ctx.has_focus(s.stepper));
  press(ctx, v.h, ValueAction::ValueUp);
  build_scene(ctx, v.h, s);
  CHECK(s.volume == 6);
  CHECK(selection(s) == 1);
  press(ctx, v.h, ValueAction::ValueDown);
  build_scene(ctx, v.h, s);
  CHECK(s.volume == 5);

  // Key repeat paces a held value key the way it paces a stepper arrow.
  const size_t repeat =
      magic_enum::enum_index<ValueAction>(ValueAction::ValueUp).value();
  ctx.all_actions_repeat[repeat] = true;
  frame_pass(ctx, v.h);
  build_scene(ctx, v.h, s);
  CHECK(s.volume == 6);

  // Down on the stepper is still navigation, and Right still steps it.
  press(ctx, v.h, ValueAction::WidgetDown);
  CHECK(!ctx.has_focus(s.stepper));
  CHECK(s.volume == 6);
  ctx.set_focus(s.stepper);
  press(ctx, v.h, ValueAction::WidgetRight);
  build_scene(ctx, v.h, s);
  CHECK(s.volume == 7);
}

TEST(an_enum_without_the_pair_behaves_as_it_did) {
  using Plain = UIContext<ui_test::TestInputAction>;
  CHECK(!Plain::has_value_action_pair());
  CHECK(Plain::value_action_problems({}).empty());
  CHECK(!HandleValueInput<ui_test::TestInputAction>{}.should_iterate());

  ImmTestHarness h;
  auto &ctx = h.context();
  Scene s;
  build_scene(ctx, h, s);
  ctx.set_focus(s.tray_id);
  press(ctx, h, ui_test::TestInputAction::WidgetDown);
  CHECK(selection(s) == 1);
  CHECK(ctx.has_focus(s.tray_id));
  press(ctx, h, ui_test::TestInputAction::WidgetNext);
  CHECK(ctx.has_focus(s.stepper));
  press(ctx, h, ui_test::TestInputAction::WidgetRight);
  build_scene(ctx, h, s);
  CHECK(s.volume == 6);
  press(ctx, h, ui_test::TestInputAction::WidgetDown);
  CHECK(!ctx.has_focus(s.stepper));
}

TEST(sliders_and_custom_widgets_can_take_value_keys) {
  ValueHarness v;
  auto &ctx = v.context();
  float level = 0.5f;
  int custom = 2;
  EntityID custom_id = -1;
  const auto build = [&] {
    v.h.begin_frame();
    slider(ctx, mk(v.h.root(), 0), level,
           ComponentConfig{}
               .with_label("Music")
               .with_size({pixels(320), pixels(44)})
               .with_absolute_position(60, 60)
               .with_skip_grid_snap(true));
    auto mine =
        div(ctx, mk(v.h.root(), 1),
            ComponentConfig{}
                .with_label("Custom")
                .with_size({pixels(200), pixels(44)})
                .with_absolute_position(60, 150)
                .with_skip_grid_snap(true));
    custom_id = mine.ent().id;
    mine.ent().addComponentIfMissing<HasValueListener>(
        [&](Entity &, int dir) { custom += dir; });
    v.h.layout_only();
  };
  build();
  UIComponent *bg = v.h.find("slider_background");
  CHECK(bg != nullptr);
  if (!bg)
    return;
  ctx.set_focus(bg->id);
  press(ctx, v.h, ValueAction::ValueUp);
  build();
  CHECK(level > 0.505f && level < 0.515f);

  CHECK(ctx.is_tab_focusable(
      UICollectionHolder::getEntityForID(custom_id).asE()));
  ctx.set_focus(custom_id);
  press(ctx, v.h, ValueAction::ValueDown);
  CHECK(custom == 1);
  press(ctx, v.h, ValueAction::WidgetDown);
  CHECK(custom == 1);
}

TEST(a_colliding_binding_is_logged_once_and_refused) {
  using Ctx = UIContext<ValueAction>;
  const auto defaults = ui::default_keymap<ValueAction>();
  CHECK(Ctx::value_action_problems(defaults).empty());
  const auto page_up = defaults.at(static_cast<int>(ValueAction::ValueUp));
  CHECK(page_up.size() == 1);
  CHECK(std::get<input::KeyChord>(page_up[0]).key == keys::PAGE_UP);
  const auto page_down =
      defaults.at(static_cast<int>(ValueAction::ValueDown));
  CHECK(std::get<input::KeyChord>(page_down[0]).key == keys::PAGE_DOWN);
  CHECK(!ui::default_keymap<ui_test::TestInputAction>().empty());

  auto colliding = defaults;
  colliding[static_cast<int>(ValueAction::ValueDown)] = {keys::DOWN};
  const auto problems = Ctx::value_action_problems(colliding);
  CHECK(problems.size() == 1);
  CHECK(problems[0].find("ValueDown") != std::string::npos);
  CHECK(problems[0].find("WidgetDown") != std::string::npos);
  CHECK(problems[0].find("refused") != std::string::npos);

  // A chord on the same key is not a collision; collection already gives the
  // more specific match the press.
  auto chorded = defaults;
  chorded[static_cast<int>(ValueAction::ValueDown)] = {
      input::KeyChord{keys::DOWN, input::KeyChord::MOD_SHIFT}};
  CHECK(Ctx::value_action_problems(chorded).empty());

  ValueHarness v;
  auto &ctx = v.context();
  Scene s;
  build_scene(ctx, v.h, s);
  ctx.set_focus(s.stepper);
  log_lines().clear();
  ctx.refresh_value_actions(colliding);
  const size_t logged = log_lines().size();
  CHECK(logged == 1);
  CHECK(log_lines()[0].find("[ERROR]") == 0);
  ctx.refresh_value_actions(colliding);
  CHECK(log_lines().size() == logged);

  press(ctx, v.h, ValueAction::ValueUp);
  build_scene(ctx, v.h, s);
  CHECK(s.volume == 5);
  // Focus movement is untouched while the value pair is refused.
  ctx.set_focus(s.tray_id);
  press(ctx, v.h, ValueAction::WidgetDown);
  CHECK(selection(s) == 1);

  // Fixing the binding at runtime puts the keys back to work.
  ctx.refresh_value_actions(defaults);
  CHECK(ctx.value_problems.empty());
  ctx.set_focus(s.stepper);
  press(ctx, v.h, ValueAction::ValueUp);
  build_scene(ctx, v.h, s);
  CHECK(s.volume == 6);
}

TEST(the_frame_loop_checks_the_plain_mapping_and_a_half_pair_refuses) {
  using Half = UIContext<HalfAction>;
  CHECK(!Half::has_value_action_pair());
  const auto half = Half::value_action_problems({});
  CHECK(half.size() == 1);
  CHECK(half[0].find("pair") != std::string::npos);
  CHECK(!ui::default_keymap<HalfAction>().contains(
      static_cast<int>(HalfAction::ValueUp)));

  ValueHarness v;
  auto &ctx = v.context();
  auto mapping = ui::default_keymap<ValueAction>();
  mapping[static_cast<int>(ValueAction::ValueUp)] = {keys::UP};
  Entity &holder = EntityHelper::createPermanentEntity();
  holder.addComponent<input::ProvidesInputMapping>(mapping);
  EntityHelper::registerSingleton<input::ProvidesInputMapping>(holder);
  log_lines().clear();
  BeginUIContextManager<ValueAction> begin;
  begin.for_each_with(*v.ctx_entity, ctx, 0.016f);
  CHECK(ctx.value_problems.size() == 1);
  CHECK(log_lines().size() == 1);
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<input::ProvidesInputMapping>());
  holder.cleanup = true;
}

TEST(value_screenshot) {
  ValueHarness v;
  auto &ctx = v.context();
  Scene s;
  build_scene(ctx, v.h, s);
  ctx.set_focus(s.tray_id);
  press(ctx, v.h, ValueAction::WidgetDown);
  press(ctx, v.h, ValueAction::WidgetNext);
  press(ctx, v.h, ValueAction::ValueUp);
  build_scene(ctx, v.h, s);
  press(ctx, v.h, ValueAction::ValueUp);
  build_scene(ctx, v.h, s);
  CHECK(selection(s) == 1);
  CHECK(s.volume == 7);
  CHECK(ctx.has_focus(s.stepper));

  ctx.theme.focus = Color{255, 170, 0, 255};
  ComputeVisualFocusId<ValueAction> derive;
  derive.for_each_with(*v.ctx_entity, ctx, 0.f);
  CHECK(ctx.visual_focus_id == s.stepper);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{13, 17, 28, 255});
  RenderImm<ValueAction>{}.for_each_with_derived(v.h.root(), ctx, fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  const auto count = [&](RectangleType r, auto wanted) {
    int n = 0;
    for (int y = std::max(0, static_cast<int>(r.y));
         y < std::min(capture->height, static_cast<int>(r.y + r.height)); ++y)
      for (int x = std::max(0, static_cast<int>(r.x));
           x < std::min(capture->width, static_cast<int>(r.x + r.width)); ++x) {
        const size_t o = (static_cast<size_t>(y) * capture->width + x) * 4;
        if (wanted(capture->pixels[o], capture->pixels[o + 1],
                   capture->pixels[o + 2]))
          ++n;
      }
    return n;
  };
  const RectangleType tray_rect =
      UICollectionHolder::getEntityForID(s.tray_id)
          .asE()
          .get<UIComponent>()
          .rect();
  const RectangleType stepper_rect =
      UICollectionHolder::getEntityForID(s.stepper)
          .asE()
          .get<UIComponent>()
          .rect();
  const int teal = count(tray_rect, [](int r, int g, int b) {
    return r < 50 && g > 80 && b > 80;
  });
  const int ring = count(stepper_rect, [](int r, int g, int b) {
    return r > 220 && g > 120 && g < 210 && b < 80;
  });
  fprintf(stderr, "        tray chosen pixels=%d stepper ring=%d\n", teal, ring);
  CHECK(teal > 1000);
  CHECK(ring > 80);
  raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                    capture->width, capture->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, "/tmp/puz-value-up-down.png"));
  CHECK(std::filesystem::exists("/tmp/puz-value-up-down.png"));
  img.data = nullptr;
}

int main() {
  log_sink_fn = capture_log;
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("value up/down");
  graphics::shutdown();
  return result;
}

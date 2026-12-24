// A mouse-only app declares None and its own actions, nothing else. The UI
// systems still compile, the pointer still clicks, and every keyboard path
// the enum did not ask for stays inert instead of crashing or logging.

#define AFTER_HOURS_INPUT_VALIDATION_ASSERT 1
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>
#include <afterhours/src/plugins/ui/utilities.h>

#include <cstdio>
#include <cstdlib>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

enum struct MouseOnlyAction { None, PlacePiece, Pause };
enum struct ArrowsOnlyAction { None, WidgetUp, WidgetDown };

namespace {

std::string captured;
void capture_log(const char *, const char *message) { captured += message; }

template <typename Action> struct Harness {
  EntityCollection &coll = UICollectionHolder::get().collection;
  UIContext<Action> *ctx = nullptr;
  Entity *root_entity = nullptr;
  Harness() {
    imm::clear_existing_ui_elements();
    if (!EntityHelper::has_singleton<TextMeasureCache>()) {
      Entity &tm = EntityHelper::createPermanentEntity();
      auto &cache = tm.addComponent<TextMeasureCache>();
      cache.set_measure_function([](std::string_view text, std::string_view,
                                    float font_size, float) {
        return Vector2Type{static_cast<float>(text.size()) * font_size * 0.5f,
                           font_size};
      });
      EntityHelper::registerSingleton<TextMeasureCache>(tm);
    }
    if (!EntityHelper::has_singleton<
            window_manager::ProvidesCurrentResolution>()) {
      Entity &res = EntityHelper::createPermanentEntity();
      res.addComponent<window_manager::ProvidesCurrentResolution>(
          window_manager::Resolution{800, 600});
      EntityHelper::registerSingleton<
          window_manager::ProvidesCurrentResolution>(res);
    }
    Entity *ctx_entity = &coll.createEntity();
    ctx = &ctx_entity->addComponent<UIContext<Action>>();
    ctx->screen_width = 800;
    ctx->screen_height = 600;
    root_entity = &coll.createEntity();
    root_entity->addComponent<UIComponent>(root_entity->id);
    root_entity->addComponent<AutoLayoutRoot>();
    root_entity->get<UIComponent>().set_desired_width(pixels(800));
    root_entity->get<UIComponent>().set_desired_height(pixels(600));
  }
  ~Harness() {
    for (const auto &e : coll.get_entities())
      if (e) e->cleanup = true;
    coll.cleanup();
    imm::clear_existing_ui_elements();
  }
  UIContext<Action> &context() { return *ctx; }
  Entity &root() { return *root_entity; }
  void begin_frame() {
    coll.merge_entity_arrays();
    for (const auto &e : coll.get_entities())
      if (e && e->template has<UIComponent>()) e->template get<UIComponent>().children.clear();
  }
  void layout_only() {
    coll.merge_entity_arrays();
    auto &entities = coll.get_entities();
    EntityID max_id = 0;
    for (const auto &e : entities)
      if (e) max_id = std::max(max_id, e->id);
    std::vector<Entity *> mapping(static_cast<size_t>(max_id) + 1, nullptr);
    for (const auto &e : entities)
      if (e) mapping[static_cast<size_t>(e->id)] = e.get();
    AutoLayout::autolayout(root_entity->get<UIComponent>(), {800, 600},
                           mapping, false, 1.0f);
    for (const auto &e : entities)
      if (e && e->template has<UIComponent>())
        e->template get<UIComponent>().was_rendered_to_screen = true;
  }
  UIComponent *find(const std::string &name) {
    for (const auto &e : coll.get_entities())
      if (e && e->template has<UIComponentDebug>() &&
          e->template get<UIComponentDebug>().name() == name)
        return &e->template get<UIComponent>();
    return nullptr;
  }
};

template <typename Action>
void click_at(Harness<Action> &h, float x, float y) {
  auto &ctx = h.context();
  ctx.mouse.pos = {x, y};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.press_moved = false;
  ctx.set_hot(ctx.ROOT);
  ctx.set_active(ctx.ROOT);
  ResolveHitTarget<Action> resolver;
  resolver.context = &ctx;
  resolver.resolve();
  HandleClicks<Action> clicks;
  clicks.context = &ctx;
  for (const auto &e : h.coll.get_entities())
    if (e && e->template has<UIComponent>() && e->template has<HasClickListener>())
      clicks.for_each_with(*e, e->template get<UIComponent>(),
                           e->template get<HasClickListener>(), 0.f);
  ctx.mouse.just_pressed = false;
  ctx.mouse.left_down = false;
}

ComponentConfig box(float x, float y, float w, float hh, Color bg,
                    const std::string &name) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(hh)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true)
      .with_custom_background(bg)
      .with_custom_text_color(Color{235, 240, 248, 255})
      .with_font_size(pixels(22.f))
      .with_debug_name(name);
}

} // namespace

TEST(absent_core_actions_are_inert_and_consume_nothing) {
  UIContext<MouseOnlyAction> ctx;
  CHECK(!UIContext<MouseOnlyAction>::core_action("WidgetPress").has_value());
  CHECK(UIContext<MouseOnlyAction>::core_action("PlacePiece") ==
        MouseOnlyAction::PlacePiece);
  ctx.last_action = MouseOnlyAction::PlacePiece;
  bool any = false;
  for (int frame = 0; frame < 120; ++frame)
    any = any || ctx.pressed_named("WidgetPress") ||
          ctx.pressed_named("MenuBack") ||
          ctx.pressed_or_repeat_named("WidgetLeft") ||
          ctx.is_held_down_named("WidgetMod");
  CHECK(!any);
  CHECK(ctx.last_action == MouseOnlyAction::PlacePiece);
  CHECK(ctx.pressed(MouseOnlyAction::PlacePiece));
  // An enumerator magic_enum cannot index answers false rather than aborting.
  CHECK(!ctx.pressed_or_repeat(static_cast<MouseOnlyAction>(99)));
  CHECK(!ctx.is_held_down(static_cast<MouseOnlyAction>(99)));
}

TEST(validation_and_keymap_need_only_none) {
  captured.clear();
  const auto previous = log_sink_fn;
  log_sink_fn = &capture_log;
  SystemManager sm;
  enforce_singletons<MouseOnlyAction>(sm);
  log_sink_fn = previous;
  CHECK(captured.find("Widget") == std::string::npos);
  CHECK(default_keymap<MouseOnlyAction>().empty());
  CHECK(!default_keymap<DefaultAction>().empty());
}

TEST(the_whole_ui_system_list_instantiates) {
  auto post = make_post_layout_systems<MouseOnlyAction>();
  auto layout = make_layout_systems<MouseOnlyAction>();
  CHECK(post.size() > 10);
  CHECK(!layout.empty());
  UIPluginPostUpdateBridge<MouseOnlyAction> updates;
  UIPluginRenderBridge<MouseOnlyAction> renders(MouseOnlyAction::None, false);
  UIPluginRenderBridge<MouseOnlyAction> batched(MouseOnlyAction::None, true);
  CHECK(!updates.systems.empty());
  CHECK(!renders.systems.empty());
  CHECK(!batched.systems.empty());
}

TEST(arrows_alone_still_move_focus) {
  Harness<ArrowsOnlyAction> h;
  h.begin_frame();
  auto first = button(h.context(), mk(h.root(), 0),
                      box(20, 20, 160, 44, {50, 70, 100, 255}, "first")
                          .with_label("First"));
  auto second = button(h.context(), mk(h.root(), 1),
                       box(20, 80, 160, 44, {50, 70, 100, 255}, "second")
                           .with_label("Second"));
  h.layout_only();
  h.context().set_focus(first.id());
  h.context().last_action = ArrowsOnlyAction::WidgetDown;
  h.context().process_tabbing(first.id());
  CHECK(h.context().has_focus(second.id()));
  CHECK(h.context().last_action == ArrowsOnlyAction::None);
}

TEST(a_full_enum_still_activates_from_the_keyboard) {
  Harness<DefaultAction> h;
  h.begin_frame();
  auto btn = button(h.context(), mk(h.root(), 0),
                    box(20, 20, 160, 44, {50, 70, 100, 255}, "go")
                        .with_label("Go"));
  h.layout_only();
  h.context().set_focus(btn.id());
  h.context().last_action = DefaultAction::WidgetPress;
  HandleClicks<DefaultAction> clicks;
  clicks.context = &h.context();
  clicks.for_each_with(btn.ent(), btn.ent().get<UIComponent>(),
                       btn.ent().get<HasClickListener>(), 0.f);
  CHECK(btn.ent().get<HasClickListener>().down);
  CHECK(h.context().last_action == DefaultAction::None);
}

TEST(mouse_only_screen_clicks_and_renders) {
  Harness<MouseOnlyAction> h;
  std::string name = "Sunday puzzle";
  std::string notes = "Corner pieces first.";
  std::vector<std::string> sizes = {"500 pieces", "1000 pieces"};
  size_t size_idx = 1;
  bool clicked = false;
  auto build = [&]() {
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        box(70, 60, 660, 470, {24, 30, 44, 255}, "panel"));
    div(h.context(), mk(h.root(), 1),
        box(110, 92, 420, 44, {24, 30, 44, 255}, "title")
            .with_label("Puzzle table")
            .with_alignment(TextAlignment::Left)
            .with_font_size(pixels(32.f)));
    auto start = button(h.context(), mk(h.root(), 2),
                        box(110, 160, 260, 56, clicked ? Color{38, 150, 105, 255}
                                                       : Color{54, 96, 180, 255},
                            "start")
                            .with_label(clicked ? "Puzzle started" : "Start puzzle"));
    button(h.context(), mk(h.root(), 3),
           box(390, 160, 200, 56, {58, 66, 88, 255}, "later")
               .with_label("Later"));
    dropdown(h.context(), mk(h.root(), 4), sizes, size_idx,
             box(110, 250, 260, 50, {38, 46, 66, 255}, "size"));
    imm::text_input(h.context(), mk(h.root(), 5), name,
                    box(110, 330, 340, 50, {38, 46, 66, 255}, "name"));
    imm::text_area(h.context(), mk(h.root(), 6), notes,
                   box(110, 410, 340, 76, {38, 46, 66, 255}, "notes").with_font_size(pixels(18.f)));
    if (clicked)
      div(h.context(), mk(h.root(), 7),
          box(390, 250, 300, 44, {24, 30, 44, 255}, "status")
              .with_label("Clicked with the mouse")
              .with_alignment(TextAlignment::Left)
              .with_custom_text_color(Color{120, 230, 180, 255}));
    h.layout_only();
    return start.id();
  };

  const EntityID start_id = build();
  captured.clear();
  const auto previous = log_sink_fn;
  log_sink_fn = &capture_log;
  // Keyboard paths run every frame; none of them may log about the enum.
  h.context().set_focus(start_id);
  bool steady = true;
  for (int frame = 0; frame < 60; ++frame) {
    h.context().last_action = MouseOnlyAction::Pause;
    h.context().process_tabbing(start_id);
    steady = steady && h.context().has_focus(start_id) &&
             h.context().last_action == MouseOnlyAction::Pause;
  }
  CHECK(steady);
  log_sink_fn = previous;
  CHECK(captured.find("Widget") == std::string::npos);
  CHECK(captured.find("missing value") == std::string::npos);

  UIComponent *start = h.find("start");
  CHECK(start != nullptr);
  if (!start) return;
  const auto rect = start->rect();
  click_at(h, rect.x + rect.width / 2.f, rect.y + rect.height / 2.f);
  Entity &start_ent = UICollectionHolder::getEntityForIDEnforce(start_id);
  CHECK(start_ent.get<HasClickListener>().down);
  CHECK(h.context().has_focus(start_id));
  clicked = start_ent.get<HasClickListener>().down;

  build();
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{10, 13, 22, 255});
  RenderImm<MouseOnlyAction>{}.for_each_with_derived(h.root(), h.context(),
                                                     fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture) return;
  const auto px = [&](int x, int y) {
    const size_t o = (static_cast<size_t>(y) * capture->width + x) * 4;
    return std::array<int, 3>{capture->pixels[o], capture->pixels[o + 1],
                              capture->pixels[o + 2]};
  };
  const auto inside = px(130, 188);
  CHECK(inside[1] > 100 && inside[1] > inside[0]); // the green clicked button
  if (const char *shot = std::getenv("AH_SHOT")) {
    raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                      capture->width, capture->height, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    CHECK(raylib::ExportImage(img, shot));
    img.data = nullptr;
  }
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("mouse only actions");
  graphics::shutdown();
  return result;
}

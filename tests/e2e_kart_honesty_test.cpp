// Kart's five lying e2e commands, driven the way a game drives them.
//
// Calling a handler directly couldn't have caught any of these: the parser
// threw the tolerance away before the handler saw it, the tray only exists
// once a real frame rebuilds the widget, and a drag is a claim about what
// several frames sampled. So the fixture below runs actual .e2e scripts
// through E2ERunner and the full handler pack, then a real UI frame --
// build, UIPluginPostUpdateBridge, UIPluginRenderBridge on the none
// backend -- in E2EApp::tick's order.

#define AFTER_HOURS_ENABLE_E2E_TESTING
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/runner.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::testing;
using Action = ui_test::TestInputAction;

namespace {

struct ScriptFile {
  std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("afterhours-kart-parse-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::filesystem::path path;
  ScriptFile(const std::string &text, const std::string &name) {
    std::filesystem::create_directory(directory);
    path = directory / (name + ".e2e");
    std::ofstream(path) << text;
  }
  ~ScriptFile() { std::filesystem::remove_all(directory); }
};

inline std::string &captured_log() { static std::string s; return s; }

struct App {
  // Its own default collection, set before the harness builds anything:
  // the bridges look their singletons up there, and registerSingleton
  // won't replace one left by an earlier test.
  EntityCollection collection;
  bool default_set = (EntityHelper::set_default_collection(&collection), true);
  ui_test::ImmTestHarness h;
  SystemManager handlers;
  ui::UIPluginPostUpdateBridge<Action> post;
  ui::UIPluginRenderBridge<Action> render_bridge{Action::None, false};
  std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("afterhours-kart-honesty-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  std::function<void()> build;
  std::function<void()> draw_world;
  std::function<void()> after_frame;
  std::string &log = captured_log();
  bool render_ui = true;
  int frames = 0;

  App() {
    std::filesystem::create_directory(directory);
    test_input::reset_all();
    test_input::detail::test_mode = true;
    reset_command_error_count();
    capture::enable();
    capture::clear();
    VisibleTextRegistry::instance().clear();
    log.clear();
    ::log_sink_fn = [](const char *, const char *message) {
      captured_log() += message;
      captured_log() += "\n";
    };
    Entity &ctx_e = h.context_entity();
    ctx_e.addComponentIfMissing<ui::UIEntityMappingCache>();
    ctx_e.addComponentIfMissing<ui::DragGroupState>();
    ctx_e.addComponentIfMissing<input::InputCollector>();
    auto &fm = ctx_e.addComponent<ui::FontManager>();
    fm.load_font(ui::UIComponent::DEFAULT_FONT, get_default_font());
    fm.load_font(ui::UIComponent::UNSET_FONT, get_default_font());
    fm.load_font(ui::UIComponent::SYMBOL_FONT, get_default_font());
    EntityHelper::registerSingleton<ui::UIContext<Action>>(ctx_e);
    EntityHelper::registerSingleton<ui::UIEntityMappingCache>(ctx_e);
    EntityHelper::registerSingleton<ui::DragGroupState>(ctx_e);
    EntityHelper::registerSingleton<ui::FontManager>(ctx_e);
    EntityHelper::registerSingleton<input::InputCollector>(ctx_e);
    ui_commands::register_full_pack<Action>(handlers);
  }
  ~App() {
    test_input::reset_all();
    test_input::detail::test_mode = false;
    reset_command_error_count();
    std::filesystem::remove_all(directory);
    ::log_sink_fn = nullptr;
    EntityHelper::set_default_collection(nullptr);
  }

  // BeginUIContextManager samples input::, whose none-backend branch is
  // stubs, so this is MousePointerState::update's edge logic fed from the
  // injector the way a real backend feeds it in test mode. Everything
  // after the sample -- hit resolution, clicks, drags, focus, render --
  // is the library's own.
  void sample_mouse(float dt) {
    auto &mouse = h.context().mouse;
    const auto prev = mouse;
    auto &inj = input_injector::detail::mouse;
    mouse.pos = inj.active ? input::MousePosition{inj.pos.x, inj.pos.y}
                           : input::MousePosition{-1.f, -1.f};
    mouse.delta = {mouse.pos.x - prev.pos.x, mouse.pos.y - prev.pos.y};
    mouse.moved_this_frame = mouse.moved_since(prev.pos);
    mouse.left_down = input_injector::is_mouse_button_down();
    mouse.just_pressed = !prev.left_down && mouse.left_down;
    mouse.just_released = prev.left_down && !mouse.left_down;
    mouse.right_down = input_injector::is_mouse_right_button_down();
    mouse.right_just_pressed = !prev.right_down && mouse.right_down;
    mouse.right_just_released = prev.right_down && !mouse.right_down;
    mouse.middle_down = input_injector::is_mouse_middle_button_down();
    mouse.middle_just_pressed = !prev.middle_down && mouse.middle_down;
    mouse.middle_just_released = prev.middle_down && !mouse.middle_down;
    mouse.clock_s += dt;
    if (mouse.just_pressed) {
      mouse.press_pos = mouse.pos;
      mouse.press_moved = false;
    }
    if (!mouse.left_down) {
      mouse.press_moved = false;
    } else if (!mouse.press_moved) {
      const float dx = mouse.pos.x - mouse.press_pos.x;
      const float dy = mouse.pos.y - mouse.press_pos.y;
      mouse.press_moved =
          dx * dx + dy * dy > ui::MousePointerState::press_drag_threshold_px *
                                  ui::MousePointerState::press_drag_threshold_px;
    }
  }

  void app_frame(float dt = 1.f / 60.f) {
    frames++;
    capture::begin_frame();
    h.begin_frame();
    auto &ctx = h.context();
    ctx.render_cmds.clear();
    ctx.focus_order.clear();
    ctx.dt = dt;
    ctx.last_action = Action::None;
    ctx.last_action_modifiers = 0;
    ctx.run_deferred();
    sample_mouse(dt);
    ctx.focus_source = ui::FocusSource::Grab;
    if (ctx.mouse.just_pressed) ctx.has_interacted = true;
    ctx.screen_width = 800;
    ctx.screen_height = 600;
    ctx.prev_hot_id = ctx.hot_id;
    ctx.prev_active_id = ctx.active_id;
    ctx.hot_id = ctx.ROOT;
    if (build) build();
    post.once(dt);
    if (render_ui) {
      if (draw_world) draw_world();
      render_bridge.once(dt);
    }
    if (after_frame) after_frame();
    collection.cleanup();
  }

  struct Run {
    bool finished = false;
    bool failed = false;
    bool timed_out = false;
    int frames = 0;
  };

  Run run_script(const std::string &text, int max_frames = 240,
                 const std::string &name = "script") {
    auto path = directory / (name + ".e2e");
    std::ofstream(path) << text;
    E2ERunner runner;
    runner.set_timeout(10.f);
    runner.load_script(path.string());
    int n = 0;
    for (; n < max_frames && !runner.is_finished(); ++n) {
      test_input::reset_frame();
      runner.tick(1.f / 60.f);
      collection.merge_entity_arrays();
      handlers.tick_all(EntityHelper::get_entities_for_mod(), 1.f / 60.f);
      app_frame();
    }
    return {runner.is_finished(), runner.has_failed(), runner.has_timed_out(), n};
  }
};

} // namespace

TEST(parser_keeps_documented_optional_arguments) {
  auto args_of = [](const std::string &line) {
    static int n = 0;
    ScriptFile file(line + "\n", "parse" + std::to_string(n++));
    auto cmds = parse_script(file.path.string());
    CHECK(cmds.size() == 1);
    if (cmds.empty()) return ParsedCommand{};
    return cmds.front();
  };
  auto check_args = [&](const std::string &line,
                        std::vector<std::string> expected) {
    auto cmd = args_of(line);
    CHECK(cmd.parse_error.empty());
    CHECK(cmd.args == expected);
    if (cmd.args != expected) {
      fprintf(stderr, "        %s ->", line.c_str());
      for (auto &a : cmd.args) fprintf(stderr, " [%s]", a.c_str());
      fprintf(stderr, " err=%s\n", cmd.parse_error.c_str());
    }
  };

  check_args("expect_slider max_speed 0.5 0.5", {"max_speed", "0.5", "0.5"});
  check_args("wait_until 2 expect_slider max_speed 0.5 0.5",
             {"max_speed", "0.5", "0.5"});
  check_args("wait_until_wall 2 expect_slider max_speed 0.5 0.5 under=left",
             {"max_speed", "0.5", "0.5", "under=left"});
  // The scope the ambiguity error tells scripts to add was the next
  // casualty of the same fixed counts, on every multi-argument command.
  check_args("set_slider speed 0.8 under=left", {"speed", "0.8", "under=left"});
  check_args(R"(select_dropdown "menu name" "item name" in=panel)",
             {"menu name", "item name", "in=panel"});
  check_args("expect_checkbox box true under=left", {"box", "true", "under=left"});
  check_args("expect_input_selection field 0 5 under=left",
             {"field", "0", "5", "under=left"});
  check_args("expect_window_size 1024 768", {"1024", "768"});
  check_args("mouse_move_ui row under=right",
             {"row", "center", "center", "under=right"});
  check_args("mouse_down_ui rail 20 center under=panel",
             {"rail", "20", "center", "under=panel"});
  check_args("double_click_ui field 10 20 under=panel",
             {"field", "10", "20", "under=panel"});
  check_args("triple_click_ui field under=panel",
             {"field", "center", "center", "under=panel"});
  check_args("scroll_wheel_ui rail 0 -2 under=panel",
             {"rail", "0", "-2", "under=panel"});
  // Free text stays literal; only a trailing scope comes off it.
  check_args("expect_input_text field plain  text under=left",
             {"field", "plain  text", "under=left"});
  check_args(R"(expect_input_text field "a quoted value" under=left)",
             {"field", "a quoted value", "under=left"});
  check_args(R"(expect_input_text field "keep under=left")",
             {"field", "keep under=left"});
  check_args("expect_selected_text field two words in=left",
             {"field", "two words", "in=left"});
  // Scripts in the wild already write this one.
  check_args("mouse_up 1225 700", {"1225", "700"});
  check_args("mouse_up", {});

  // Anything a fixed-shape command does not take is a parse error now,
  // not a token that quietly never existed.
  for (const char *line :
       {"expect_slider s 0.5 0.1 junk", "expect_window_size 800 600 junk",
        "click 1 2 3", "drag 1 2 3 4 5", "wait_frames 2 junk",
        "mouse_move_ui row 1 2 3", "tab junk", "screenshot name junk",
        "expect_input_text field \"x\" junk"}) {
    auto cmd = args_of(line);
    CHECK(!cmd.parse_error.empty());
    CHECK(cmd.args.empty());
  }
}

TEST(expect_slider_tolerance_and_scope_reach_the_runner) {
  App app;
  float left = 0.2f, right = 0.4737f;
  app.build = [&] {
    auto panel = [&](int i, const char *name, float x, float &value) {
      auto p = ui::imm::div(
          app.h.context(), ui::imm::mk(app.h.root(), i),
          ui::imm::ComponentConfig{}
              .with_size({ui::pixels(300), ui::pixels(60)})
              .with_absolute_position(x, 80)
              .with_debug_name(name));
      ui::imm::slider(app.h.context(), ui::imm::mk(p.ent(), 0), value,
                      ui::imm::ComponentConfig{}
                          .with_size({ui::pixels(280), ui::pixels(40)})
                          .with_debug_name("max_speed"));
    };
    panel(0, "left_panel", 40, left);
    panel(1, "right_panel", 420, right);
  };
  app.app_frame();
  auto run = app.run_script(
      "expect_slider max_speed 0.5 0.5 under=right_panel\n"
      "wait_until 1 expect_slider max_speed 0.5 0.5 under=right_panel\n");
  CHECK(run.finished);
  CHECK(!run.failed);

  app.log.clear();
  auto tight = app.run_script(
      "expect_slider max_speed 0.5 0.001 under=right_panel\n", 120, "tight");
  CHECK(tight.finished);
  CHECK(tight.failed);
  CHECK(app.log.find("max_speed") != std::string::npos);
}

TEST(select_dropdown_clicks_the_named_tray_option) {
  App app;
  std::vector<std::string> options{"First", "Second", "Third"};
  size_t selected = 0;
  Entity *holder = nullptr;
  app.build = [&] {
    auto r = ui::imm::dropdown(
        app.h.context(), ui::imm::mk(app.h.root(), 0), options, selected,
        ui::imm::ComponentConfig{}
            .with_size({ui::pixels(300), ui::pixels(40)})
            .with_absolute_position(100, 80)
            .with_label("Resolution")
            .with_debug_name("resolution"));
    holder = &r.ent();
  };
  app.app_frame();
  // wait_until too: its retry budget resets frames_alive every frame for
  // an ordinary command, which is exactly the model a multi-frame click
  // sequence must not keep its place in.
  auto run = app.run_script("wait_until 2 select_dropdown resolution Third\n");
  CHECK(run.finished);
  CHECK(!run.failed);
  CHECK(selected == 2);
  CHECK(holder && !holder->get<ui::HasDropdownState>().on);

  // The same handler system, the same script line, a different answer.
  auto again = app.run_script("select_dropdown resolution First\n", 240, "again");
  CHECK(again.finished);
  CHECK(!again.failed);
  CHECK(selected == 0);
  CHECK(holder && !holder->get<ui::HasDropdownState>().on);
}

TEST(select_dropdown_scopes_quotes_and_scrolls_the_tray) {
  App app;
  std::vector<std::string> few{"Alpha", "Beta"};
  std::vector<std::string> many;
  for (int i = 1; i <= 14; i++) many.push_back("Option " + std::to_string(i));
  size_t left = 0, right = 0;
  app.build = [&] {
    auto panel = [&](int i, const char *name, float x, float y,
                     std::vector<std::string> &options, size_t &selected) {
      auto p = ui::imm::div(
          app.h.context(), ui::imm::mk(app.h.root(), i),
          ui::imm::ComponentConfig{}
              .with_size({ui::pixels(260), ui::pixels(60)})
              .with_absolute_position(x, y)
              .with_debug_name(name));
      ui::imm::dropdown(app.h.context(), ui::imm::mk(p.ent(), 0), options,
                        selected,
                        ui::imm::ComponentConfig{}
                            .with_size({ui::pixels(240), ui::pixels(40)})
                            .with_debug_name("choice"));
    };
    panel(0, "left_panel", 40, 60, few, left);
    panel(1, "right_panel", 430, 430, many, right);
  };
  app.app_frame();
  auto run = app.run_script(
      R"(select_dropdown choice "Option 14" under=right_panel)" "\n");
  CHECK(run.finished);
  CHECK(!run.failed);
  CHECK(right == 13);
  CHECK(left == 0);
}

TEST(select_dropdown_missing_option_fails_naming_the_options) {
  App app;
  std::vector<std::string> options{"First", "Second", "Third"};
  size_t selected = 1;
  app.build = [&] {
    ui::imm::dropdown(app.h.context(), ui::imm::mk(app.h.root(), 0), options,
                      selected,
                      ui::imm::ComponentConfig{}
                          .with_size({ui::pixels(240), ui::pixels(40)})
                          .with_absolute_position(100, 80)
                          .with_debug_name("resolution"));
  };
  app.app_frame();
  app.log.clear();
  auto run = app.run_script("select_dropdown resolution Fourth\n");
  CHECK(run.finished);
  CHECK(run.failed);
  CHECK(selected == 1);
  CHECK(app.log.find("Fourth") != std::string::npos);
  CHECK(app.log.find("First") != std::string::npos);
  CHECK(app.log.find("Second") != std::string::npos);
  CHECK(app.log.find("Third") != std::string::npos);
}

TEST(select_dropdown_works_when_the_tray_is_already_open) {
  App app;
  std::vector<std::string> options{"First", "Second", "Third"};
  size_t selected = 0;
  app.build = [&] {
    ui::imm::dropdown(app.h.context(), ui::imm::mk(app.h.root(), 0), options,
                      selected,
                      ui::imm::ComponentConfig{}
                          .with_size({ui::pixels(240), ui::pixels(40)})
                          .with_absolute_position(100, 80)
                          .with_debug_name("resolution"));
  };
  app.app_frame();
  auto run = app.run_script("click_ui resolution\n"
                            "wait_frames 4\n"
                            "select_dropdown resolution Second\n");
  CHECK(run.finished);
  CHECK(!run.failed);
  CHECK(selected == 1);
}

TEST(select_dropdown_waits_for_release_activation) {
  App app;
  app.h.context().theme.click_activation_mode =
      ui::ClickActivationMode::Release;
  std::vector<std::string> options{"First", "Second", "Third"};
  size_t selected = 0;
  app.build = [&] {
    ui::imm::dropdown(app.h.context(), ui::imm::mk(app.h.root(), 0), options,
                      selected,
                      ui::imm::ComponentConfig{}
                          .with_size({ui::pixels(240), ui::pixels(40)})
                          .with_absolute_position(100, 80)
                          .with_debug_name("resolution"));
  };
  app.app_frame();
  auto run = app.run_script("select_dropdown resolution Third\n");
  CHECK(run.finished);
  CHECK(!run.failed);
  CHECK(selected == 2);
}

TEST(select_dropdown_also_picks_inline_pagination_options) {
  // Pagination carries HasDropdownState too, so the command has always
  // resolved it. It shows its options between the arrows instead of in a
  // tray, and clicking the centre picked whichever page sat there.
  App app;
  std::vector<std::string> options{"One", "Two", "Three", "Four"};
  size_t selected = 0;
  app.build = [&] {
    ui::imm::pagination(app.h.context(), ui::imm::mk(app.h.root(), 0), options,
                        selected,
                        ui::imm::ComponentConfig{}
                            .with_size({ui::pixels(480), ui::pixels(40)})
                            .with_absolute_position(80, 80)
                            .with_debug_name("page"));
  };
  app.app_frame();
  auto run = app.run_script("select_dropdown page Four\n");
  CHECK(run.finished);
  CHECK(!run.failed);
  CHECK(selected == 3);
}

TEST(expect_no_text_passes_after_a_label_free_render) {
  App app;
  app.build = [&] {
    ui::imm::div(app.h.context(), ui::imm::mk(app.h.root(), 0),
                 ui::imm::ComponentConfig{}
                     .with_size({ui::pixels(300), ui::pixels(80)})
                     .with_absolute_position(50, 50)
                     .with_debug_name("gameplay"));
  };
  auto run = app.run_script("expect_no_text \"select map\"\n");
  CHECK(run.finished);
  CHECK(!run.failed);
  CHECK(VisibleTextRegistry::instance().get_texts().empty());
  CHECK(VisibleTextRegistry::instance().generation() > 1);
}

TEST(expect_no_text_does_not_pass_before_any_render) {
  App app;
  app.render_ui = false;
  app.build = [&] {
    ui::imm::div(app.h.context(), ui::imm::mk(app.h.root(), 0),
                 ui::imm::ComponentConfig{}
                     .with_size({ui::pixels(300), ui::pixels(80)})
                     .with_label("select map")
                     .with_debug_name("menu"));
  };
  const auto before = VisibleTextRegistry::instance().generation();
  auto run = app.run_script("expect_no_text \"select map\"\n", 120);
  CHECK(run.finished);
  CHECK(run.failed);
  CHECK(VisibleTextRegistry::instance().generation() == before);
}

TEST(expect_no_text_still_fails_when_the_text_rendered) {
  App app;
  app.build = [&] {
    ui::imm::div(app.h.context(), ui::imm::mk(app.h.root(), 0),
                 ui::imm::ComponentConfig{}
                     .with_size({ui::pixels(300), ui::pixels(80)})
                     .with_absolute_position(50, 50)
                     .with_label("select map")
                     .with_debug_name("menu"));
  };
  app.log.clear();
  auto run = app.run_script("expect_no_text \"select map\"\n", 120);
  CHECK(run.finished);
  CHECK(run.failed);
  auto absent = app.run_script("expect_no_text \"paused\"\n", 120, "absent");
  CHECK(absent.finished);
  CHECK(!absent.failed);
}

TEST(texture_draws_reach_expect_drawn) {
  App app;
  app.build = [&] {
    ui::imm::div(app.h.context(), ui::imm::mk(app.h.root(), 0),
                 ui::imm::ComponentConfig{}
                     .with_size({ui::pixels(80), ui::pixels(30)})
                     .with_debug_name("hud"));
  };
  app.draw_world = [] {
    TextureType tex{64, 32};
    // The kart sprite funnel, a centred origin, plus each sibling path.
    texture_manager::draw_texture_pro(
        tex, RectangleType{0, 0, 64, 32}, RectangleType{200, 150, 64, 32},
        Vector2Type{32, 16}, 0.f, Color{255, 255, 255, 255});
    draw_texture_rec(tex, RectangleType{0, 0, -64, 32}, Vector2Type{20, 220},
                     Color{255, 0, 0, 255});
    draw_texture(tex, 300, 220, Color{0, 255, 0, 255});
    draw_texture_ex(tex, Vector2Type{420, 220}, 0.f, 0.5f,
                    Color{0, 0, 255, 255});
    draw_texture_npatch(tex, RectangleType{520, 200, 120, 60}, 8, 8, 8, 8,
                        Color{255, 255, 0, 255});
    const Vector2Type quad[4] = {{10, 300}, {70, 310}, {60, 350}, {5, 340}};
    draw_texture_quad(tex, quad, Color{255, 0, 255, 255});
  };
  auto run = app.run_script(
      "expect_drawn texture min_count=4\n"
      "expect_drawn_at texture x=168 y=134 w=64 h=32\n"
      "expect_drawn texture_npatch\n"
      "expect_drawn texture_quad\n");
  CHECK(run.finished);
  CHECK(!run.failed);

  // Rotation bounds and the off switch, directly: a 40x10 sprite turned
  // 90 degrees about its centre swaps its bounds around that centre.
  capture::clear();
  draw_texture_pro(TextureType{40, 10}, RectangleType{0, 0, 40, 10},
                   RectangleType{100, 100, 40, 10}, Vector2Type{20, 5}, 90.f,
                   Color{255, 255, 255, 255});
  CHECK(capture::calls().size() == 1);
  if (capture::calls().size() == 1) {
    const auto r = capture::calls()[0].rect;
    CHECK(capture::calls()[0].op == "texture");
    CHECK(std::abs(r.x - 95.f) < 0.01f);
    CHECK(std::abs(r.y - 80.f) < 0.01f);
    CHECK(std::abs(r.width - 10.f) < 0.01f);
    CHECK(std::abs(r.height - 40.f) < 0.01f);
  }
  capture::clear();
  capture::disable();
  draw_texture_pro(TextureType{40, 10}, RectangleType{0, 0, 40, 10},
                   RectangleType{0, 0, 40, 10}, Vector2Type{}, 33.f,
                   Color{255, 255, 255, 255});
  CHECK(capture::calls().empty());
  capture::enable();
  draw_texture_pro(TextureType{}, RectangleType{}, RectangleType{0, 0, 40, 10},
                   Vector2Type{}, 0.f, Color{255, 255, 255, 255});
  CHECK(capture::calls().empty());
}

struct DragRun {
  App::Run run;
  std::vector<float> values;
  std::vector<float> held_x;
  float value = 0.f;
};

DragRun run_slider_drag(const char *command) {
  App app;
  float value = 0.2f;
  Entity *holder = nullptr;
  app.build = [&] {
    auto r = ui::imm::slider(
        app.h.context(), ui::imm::mk(app.h.root(), 0), value,
        ui::imm::ComponentConfig{}
            .with_size({ui::pixels(400), ui::pixels(40)})
            .with_absolute_position(100, 100)
            .with_debug_name("speed"));
    holder = &r.ent();
  };
  app.app_frame();
  DragRun out;
  app.after_frame = [&] {
    if (!holder) return;
    for (auto id : holder->get<ui::UIComponent>().children) {
      auto e = ui::UICollectionHolder::getEntityForID(id);
      if (e.valid() && e.asE().has<ui::HasSliderState>())
        out.values.push_back(e.asE().get<ui::HasSliderState>().value);
    }
    if (app.h.context().mouse.left_down)
      out.held_x.push_back(app.h.context().mouse.pos.x);
  };
  out.run = app.run_script(std::string(command) + " 210 120 390 120\n");
  out.value = value;
  return out;
}

void check_real_drag(const DragRun &d) {
  CHECK(d.run.finished);
  CHECK(!d.run.failed);
  CHECK(std::abs(d.value - 0.8f) < 0.02f);
  // A click at the end point lands here too, so the final value proves
  // nothing on its own. The button has to stay down while the pointer
  // travels, and the slider has to visit the middle on the way.
  CHECK(d.held_x.size() >= 4);
  bool starts_at_handle = false, moves_while_held = false;
  for (size_t i = 0; i < d.held_x.size(); i++) {
    if (std::abs(d.held_x[i] - 210.f) < 1.f) starts_at_handle = true;
    if (i && d.held_x[i] > d.held_x[i - 1] + 5.f &&
        d.held_x[i] < 389.f)
      moves_while_held = true;
  }
  CHECK(starts_at_handle);
  CHECK(moves_while_held);
  bool middle = false;
  for (float v : d.values)
    if (v > 0.3f && v < 0.7f) middle = true;
  CHECK(middle);
}

TEST(drag_holds_the_button_while_the_slider_moves) {
  check_real_drag(run_slider_drag("drag"));
}

TEST(drag_to_shares_the_same_drag) {
  check_real_drag(run_slider_drag("drag_to"));
}

TEST(a_release_can_name_where_it_happens) {
  test_input::reset_all();
  press_mouse_at(10, 10);
  PendingE2ECommand cmd;
  cmd.name = "mouse_up";
  cmd.args = {"1225", "700"};
  ui_test::ImmTestHarness h;
  HandleMouseUpCommand{}.for_each_with(h.root(), cmd, 0.f);
  CHECK(cmd.is_consumed() && cmd.succeeded());
  CHECK(!input_injector::detail::mouse.left_down);
  CHECK(input_injector::detail::mouse.pos.x == 1225.f);
  CHECK(input_injector::detail::mouse.pos.y == 700.f);
  test_input::reset_all();
}

int main() { return ui_test::run_registered_tests("E2E kart honesty"); }

// The geometry sidecar a screenshot writes beside its PNG.
//
// This runs a real headless raylib frame rather than the recorded draw calls
// the none backend gives, because the claim under test is that the table and
// the pixels describe the same frame. Only a capture that actually reads a
// render target back can show that, so the scene moves between two captures
// and each PNG is sampled where its own JSON says the composer is.
//
// The JSON is parsed back with the library's yyjson plugin. The shipped code
// escapes strings by hand to stay header-only, and an independent parser is
// the only thing that can tell it whether it got that right.

#define FMT_HEADER_ONLY
#define AFTER_HOURS_ENABLE_E2E_TESTING
#define AFTER_HOURS_IMM_UI

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/app.h>
#include <afterhours/src/plugins/e2e_testing/ui_commands.h>
#include <afterhours/src/plugins/json.h>
#include <afterhours/src/plugins/ui.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::testing;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

int checks_run = 0;
int checks_passed = 0;

void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

// Quotes, a backslash, the control characters a debug name could carry, and
// non-ASCII text, in one name the parser has to hand back byte for byte.
const std::string kAwkwardName = "quote\"slash\\line\n\ttab \x01 \xce\xbb";

struct SceneState {
  bool moved = false;
};

struct Scene : System<DefaultUIContext> {
  SceneState &state;
  explicit Scene(SceneState &s) : state(s) {}

  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    auto transcript = div(ctx, mk(entity, 0),
                          ComponentConfig{}
                              .with_size(ComponentSize{pixels(560), pixels(150)})
                              .with_absolute_position(40, 30)
                              .with_debug_name("transcript"));
    // Taller content than the viewport, or the UI quite reasonably clamps
    // the scroll back to the top.
    div(ctx, mk(transcript.ent(), 0),
        ComponentConfig{}.with_size(ComponentSize{pixels(560), pixels(600)}));
    auto &scroll = transcript.ent().addComponentIfMissing<HasScrollView>();
    scroll.content_size = {560.f, 600.f};
    scroll.scroll_to({0.f, 42.7f});
    // Two rows sharing a name, because a list doesn't stop being a list just
    // because its rows weren't named individually.
    div(ctx, mk(entity, 1),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(200), pixels(20)})
            .with_absolute_position(40, 214)
            .with_debug_name("row"));
    div(ctx, mk(entity, 2),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(200), pixels(20)})
            .with_absolute_position(40, 190)
            .with_debug_name("row"));
    div(ctx, mk(entity, 3),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(100), pixels(20)})
            .with_absolute_position(400, 190)
            .with_debug_name(kAwkwardName));
    // No debug name of its own, only a label to derive one from.
    div(ctx, mk(entity, 4),
        ComponentConfig{}
            .with_label("Unnamed")
            .with_size(ComponentSize{pixels(100), pixels(20)})
            .with_absolute_position(400, 220));
    div(ctx, mk(entity, 5),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(100.6f), pixels(25.6f)})
            .with_absolute_position(10.40625f, 244.40625f)
            .with_debug_name("subpixel_row"));
    div(ctx, mk(entity, 6),
        ComponentConfig{}
            .with_custom_background(Color{210, 30, 30, 255})
            .with_size(ComponentSize{pixels(560), pixels(64)})
            .with_absolute_position(40, state.moved ? 280.f : 318.f)
            .with_debug_name("composer"));
  }
};

std::filesystem::path work_dir() {
  return std::filesystem::temp_directory_path() / "afterhours-geometry-test";
}

std::string read_file(const std::filesystem::path &path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

std::vector<Json> elements_named(const Json &table, const std::string &name) {
  std::vector<Json> found;
  for (const Json &element : table["elements"])
    if (element["name"].get<std::string>() == name)
      found.push_back(element);
  return found;
}

// One pixel of a PNG on disk, decoded by raylib rather than trusted.
Color pixel_at(const std::filesystem::path &path, int x, int y) {
  const std::string bytes = read_file(path);
  raylib::Image image = raylib::LoadImageFromMemory(
      ".png", reinterpret_cast<const unsigned char *>(bytes.data()),
      static_cast<int>(bytes.size()));
  if (!image.data)
    return Color{0, 0, 0, 0};
  raylib::ImageFormat(&image, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
  const auto *pixels = static_cast<const unsigned char *>(image.data);
  const std::size_t at =
      (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
       static_cast<std::size_t>(x)) *
      4;
  Color colour{pixels[at], pixels[at + 1], pixels[at + 2], pixels[at + 3]};
  raylib::UnloadImage(image);
  return colour;
}

bool is_composer_red(Color c) { return c.r > 180 && c.g < 80 && c.b < 80; }

struct Host {
  SystemManager systems;
  SceneState state;

  Host() {
    input::add_singleton_components(EntityHelper::createEntity(),
                                    ui::default_keymap<DefaultAction>());
    input::register_update_systems(systems);
    ui::setup_with_resolution<>(systems, window_manager::Resolution{640, 400},
                                std::make_unique<Scene>(state));
    ui::register_render_systems<DefaultAction>(systems);
  }

  void render() {
    graphics::begin_frame();
    graphics::clear_background(Color{18, 20, 26, 255});
    systems.run(1.f / 60.f);
    graphics::end_frame();
  }

  // The loop attach() runs, spelled out: tick the runner, draw the frame it
  // asked about, then capture before anything ticks again.
  void run(E2EApp &app) {
    for (int frame = 0; frame < 200; ++frame) {
      if (app.finished() && app.pending_screenshot.empty())
        break;
      if (!app.finished())
        app.tick(1.f / 60.f);
      render();
      app.post_render(graphics::get_render_texture());
    }
  }

  std::unique_ptr<E2EApp> script(const std::string &name,
                                 const std::string &body,
                                 std::vector<std::string> extra = {},
                                 bool with_geometry = true) {
    const auto path = work_dir() / (name + ".e2e");
    std::ofstream(path) << body;
    std::vector<std::string> storage{"game", "--headless", "--test-script",
                                     path.string(), "--screenshot-dir",
                                     work_dir().string()};
    storage.insert(storage.end(), extra.begin(), extra.end());
    std::vector<char *> argv;
    for (std::string &arg : storage)
      argv.push_back(arg.data());
    auto app = E2EApp::create(
        static_cast<int>(argv.size()), argv.data(),
        [this](SystemManager &handlers) {
          ui_commands::register_ui_commands<DefaultAction>(handlers);
          register_command(handlers, "move_scene",
                           [this](PendingE2ECommand &cmd) {
                             state.moved = true;
                             cmd.consume();
                           });
        });
    if (app && with_geometry)
      app->geometry_source = ui_commands::screenshot_geometry_json;
    return app;
  }
};

void command_syntax() {
  // A host that only ever wanted the name can't honour the flag, and saying
  // so beats a PNG whose sidecar never arrives.
  EntityCollection coll;
  Entity &entity = coll.createEntity();
  PendingE2ECommand legacy;
  legacy.name = "screenshot";
  legacy.args = {"menu", "--geometry"};
  HandleScreenshotCommand([](const std::string &) { return true; })
      .for_each_with(entity, legacy, 0.f);
  check(legacy.is_consumed() && !legacy.succeeded() &&
            legacy.error_message.find("geometry_source") != std::string::npos,
        "a string callback refuses --geometry out loud");

  PendingE2ECommand plain;
  plain.name = "screenshot";
  plain.args = {"menu"};
  std::string seen;
  HandleScreenshotCommand([&](const std::string &name) { seen = name; })
      .for_each_with(entity, plain, 0.f);
  check(plain.succeeded() && seen == "menu",
        "an existing string callback still gets plain screenshots");

  PendingE2ECommand typo;
  typo.name = "screenshot";
  typo.args = {"menu", "--geometery"};
  HandleScreenshotCommand(
      [](const ScreenshotRequest &) { return true; })
      .for_each_with(entity, typo, 0.f);
  check(!typo.succeeded() &&
            typo.error_message.find("unknown option") != std::string::npos,
        "a typo'd option fails instead of being dropped by the parser");

  // screenshot_presented used to take the rest of the line as its name.
  const auto path = work_dir() / "presented.e2e";
  std::ofstream(path) << "screenshot_presented menu --geometry\n";
  const auto parsed = parse_script(path.string());
  check(parsed.size() == 1 &&
            parsed[0].args == std::vector<std::string>{"menu", "--geometry"},
        "screenshot_presented parses its name and its options separately");

  check(ui_commands::json_dim(std::numeric_limits<float>::quiet_NaN()) ==
                "null" &&
            ui_commands::json_dim(std::numeric_limits<float>::infinity()) ==
                "null",
        "a non-finite rect can't make the whole file unparseable");
  check(screenshot_geometry_path(E2EArgs{}, "menu.v2", "shots") ==
            "shots/menu.v2.json",
        "a name with a dot in it keeps the dot");
}

} // namespace

int main() {
  printf("Running screenshot geometry tests...\n\n");
  std::filesystem::remove_all(work_dir());
  std::filesystem::create_directories(work_dir());
  command_syntax();

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 640;
  config.height = 400;
  if (!graphics::init(config)) {
    fprintf(stderr, "  FAIL: headless graphics didn't come up\n");
    return 1;
  }
  Host host;
  host.render();

  auto app = host.script("pair",
                         "screenshot first --geometry\n"
                         "move_scene\n"
                         "screenshot second --geometry\n");
  check(app != nullptr, "the script makes an app");
  if (app)
    host.run(*app);
  check(app && !app->runner.has_failed(), "both captures pass");

  const auto first_png = work_dir() / "first.png";
  const auto second_png = work_dir() / "second.png";
  check(std::filesystem::file_size(first_png) > 0 &&
            std::filesystem::exists(work_dir() / "first.json"),
        "the geometry lands beside the PNG, under the same name");
  const Json first = Json::parse(read_file(work_dir() / "first.json"));
  const Json second = Json::parse(read_file(work_dir() / "second.json"));
  printf("%s", read_file(work_dir() / "first.json").c_str());

  check(first["screen"]["width"].get<int>() == 640 &&
            first["screen"]["height"].get<int>() == 400,
        "the table says what its rects were resolved against");
  const auto composer = elements_named(first, "composer");
  check(composer.size() == 1, "the composer is in the table once");
  if (composer.size() == 1) {
    const Json &rect = composer[0];
    check(near(rect["x"].get<float>(), 40) && near(rect["y"].get<float>(), 318) &&
              near(rect["w"].get<float>(), 560) &&
              near(rect["h"].get<float>(), 64),
          "its rect is the one the UI resolved that frame");
    check(!rect["hidden"].get<bool>() && !rect.contains("scroll_y"),
          "hidden is explicit, and scroll only appears on scroll views");
    // The pixels and the table, checked against each other rather than
    // against the constants above.
    const int x = static_cast<int>(rect["x"].get<float>() +
                                   rect["w"].get<float>() / 2);
    const int y = static_cast<int>(rect["y"].get<float>() +
                                   rect["h"].get<float>() / 2);
    check(is_composer_red(pixel_at(first_png, x, y)),
          "the PNG is red where its own JSON says the composer is");
    check(!is_composer_red(pixel_at(second_png, x, y)),
          "and the next capture isn't, because the scene moved");
  }
  const auto moved = elements_named(second, "composer");
  check(moved.size() == 1 && near(moved[0]["y"].get<float>(), 280),
        "the second table describes the second frame, not the first");
  if (moved.size() == 1)
    check(is_composer_red(pixel_at(
              second_png, 320,
              static_cast<int>(moved[0]["y"].get<float>() + 32))),
          "which its PNG agrees with");

  const auto transcript = elements_named(first, "transcript");
  check(transcript.size() == 1 &&
            near(transcript[0]["scroll_x"].get<float>(), 0) &&
            near(transcript[0]["scroll_y"].get<float>(), 42.7f),
        "a scroll view reports where it's scrolled to");
  const auto rows = elements_named(first, "row");
  check(rows.size() == 2 && near(rows[0]["y"].get<float>(), 190) &&
            near(rows[1]["y"].get<float>(), 214),
        "duplicate names each keep a row, in reading order");
  check(elements_named(first, "Unnamed").empty(),
        "a label-derived name isn't an address, so it isn't listed");
  const auto awkward = elements_named(first, kAwkwardName);
  check(awkward.size() == 1,
        "quotes, backslashes, control characters and UTF-8 survive the "
        "round trip through an independent parser");
  const auto subpixel = elements_named(first, "subpixel_row");
  check(subpixel.size() == 1 && near(subpixel[0]["x"].get<float>(), 10.40625f) &&
            near(subpixel[0]["y"].get<float>(), 244.40625f) &&
            near(subpixel[0]["w"].get<float>(), 100.6f),
        "subpixel layout isn't rounded away on its way out");

  // hidden, the way dump_ui_test reaches it: the UI doesn't mark a hidden
  // widget rendered, so this flips one that was.
  for (const auto &entity :
       UICollectionHolder::get().collection.get_entities())
    if (entity && entity->has<UIComponentDebug>() &&
        entity->get<UIComponentDebug>().name_value == "composer")
      entity->get<UIComponent>().should_hide = true;
  const Json hidden = Json::parse(ui_commands::screenshot_geometry_json());
  const auto hidden_composer = elements_named(hidden, "composer");
  check(hidden_composer.size() == 1 && hidden_composer[0]["hidden"].get<bool>(),
        "a hidden widget says so");

  for (const auto &entity :
       UICollectionHolder::get().collection.get_entities())
    if (entity && entity->has<UIComponent>())
      entity->get<UIComponent>().should_hide = false;
  host.render();

  // Off by default, and a plain recapture doesn't leave the old table beside
  // new pixels.
  auto plain = host.script("plain", "screenshot plain\nscreenshot first\n");
  if (plain)
    host.run(*plain);
  check(std::filesystem::exists(work_dir() / "plain.png") &&
            !std::filesystem::exists(work_dir() / "plain.json"),
        "no flag means no sidecar");
  check(std::filesystem::exists(first_png) &&
            !std::filesystem::exists(work_dir() / "first.json"),
        "recapturing without geometry drops the table that described the "
        "old pixels");

  // The run-level flag, for scripts that don't spell it.
  auto whole_run = host.script("whole", "screenshot whole\n",
                               {"--screenshot-geometry"});
  if (whole_run)
    host.run(*whole_run);
  check(std::filesystem::exists(work_dir() / "whole.json") &&
            !elements_named(Json::parse(read_file(work_dir() / "whole.json")),
                            "composer")
                 .empty(),
        "--screenshot-geometry covers a script that never asked per capture");

  // The flag survives screenshot_fresh's wait for a newer render.
  auto fresh = host.script("fresh", "screenshot_fresh fresh --geometry\n");
  if (fresh)
    host.run(*fresh);
  check(fresh && !fresh->runner.has_failed() &&
            std::filesystem::exists(work_dir() / "fresh.png") &&
            std::filesystem::exists(work_dir() / "fresh.json"),
        "screenshot_fresh writes the pair too");

  // Asking a host that can't answer.
  auto unwired = host.script("unwired", "screenshot unwired --geometry\n", {},
                             false);
  if (unwired)
    host.run(*unwired);
  check(unwired && unwired->runner.has_failed() &&
            !std::filesystem::exists(work_dir() / "unwired.png"),
        "--geometry without a geometry_source fails the command");

  graphics::shutdown();
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}

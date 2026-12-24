// Footsteps and zone fades through a fake sink, a smoke test of the real
// sound_system sink with audio disabled, and a frame drawn from the walk
// the simulation actually took: surface map, zones, step dots, gain curves.
#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>
#include <afterhours/src/plugins/spatial_ambience.h>

#include <cmath>
#include <cstdio>
#include <format>
#include <map>
#include <string>
#include <vector>

using namespace afterhours;
namespace sa = afterhours::spatial_ambience;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static bool near(float a, float b, float eps = 0.02f) {
  return std::fabs(a - b) < eps;
}

struct Heard {
  struct Play { std::string sound; float volume; float pitch; Vec3 at; };
  std::vector<Play> plays;
  std::map<std::string, float> gains;
  std::vector<std::string> captions;

  sa::Sink sink() {
    return {[this](std::string_view s, float v, float p, Vec3 at) {
              plays.push_back({std::string(s), v, p, at});
            },
            [this](const sa::Zone &z, float gain) { gains[z.name] = gain; }};
  }
};

static sa::Ambience make(Heard &heard) {
  sa::Ambience a(42);
  a.sink = heard.sink();
  a.caption_hook = [&heard](std::string_view, std::string_view text,
                            std::optional<Vec3>, float, float) {
    heard.captions.emplace_back(text);
  };
  a.surface_at = [](Vec3 p) {
    if (p.x > 14.f && p.x < 20.f)
      return std::string("wood"); // the bridge
    return std::string(p.x < 8.f ? "grass" : p.x <= 14.f ? "gravel" : "sand");
  };
  a.add_surface({.surface = "grass",
                 .sounds = {"step_grass_a", "step_grass_b", "step_grass_c"},
                 .caption = "[footsteps on grass]"});
  a.add_surface({.surface = "gravel",
                 .sounds = {"step_gravel_a", "step_gravel_b"},
                 .caption = "[footsteps on gravel]"});
  a.add_surface({.surface = "wood", .sounds = {"step_wood_a", "step_wood_b"},
                 .caption = "[boards creak]"});
  a.add_surface({.surface = "default", .sounds = {"step_soft"}});
  a.add_zone({.name = "meadow", .sound = "meadow_loop", .center = {2, 0, 4},
              .inner_radius = 4.f, .outer_radius = 12.f, .volume = 0.8f,
              .caption = "[meadow birdsong]"});
  a.add_zone({.name = "stream", .sound = "stream_loop", .center = {17, 0, 4},
              .inner_radius = 3.f, .outer_radius = 11.f,
              .caption = "[stream babbling]"});
  a.add_zone({.name = "village", .sound = "village_loop",
              .center = {27, 0, 4}, .inner_radius = 4.f,
              .outer_radius = 12.f, .volume = 0.7f,
              .caption = "[distant village]"});
  return a;
}

int main(int argc, char **argv) {
  // Spatial curve on its own.
  sa::Zone zone{.name = "z", .sound = "s", .center = {}, .inner_radius = 3.f,
                .outer_radius = 11.f, .volume = 0.8f};
  check(near(sa::Ambience::spatial_gain(zone, {1, 0, 0}), 0.8f),
        "full inside the inner radius");
  check(sa::Ambience::spatial_gain(zone, {12, 0, 0}) == 0.f,
        "silent past the outer radius");
  check(near(sa::Ambience::spatial_gain(zone, {7, 0, 0}), 0.4f),
        "smoothstep midpoint is half");
  check(sa::Ambience::spatial_gain(zone, {10, 0, 0}) < 0.08f,
        "and the ends don't have corners");

  // Temporal fade can't jump, even when the walker teleports into a zone.
  Heard heard;
  auto ambience = make(heard);
  ambience.update(0.1f, {2, 0, 4});
  check(near(ambience.zone_gain("meadow"), 0.4f),
        "fade-in is rate limited");
  for (int i = 0; i < 10; i++)
    ambience.update(0.1f, {2, 0, 4});
  check(near(ambience.zone_gain("meadow"), 0.8f), "then it settles");
  check(heard.captions.size() == 1 && heard.captions[0] == "[meadow birdsong]",
        "zone captions itself once on becoming audible");
  auto left = ambience.update(0.1f, {40, 0, 4});
  check(left.empty() && ambience.zone_gain("meadow") > 0.f,
        "leaving fades rather than cutting");
  std::vector<sa::ZoneEvent> events;
  for (int i = 0; i < 20; i++) {
    auto e = ambience.update(0.1f, {40, 0, 4});
    events.insert(events.end(), e.begin(), e.end());
  }
  check(ambience.zone_gain("meadow") == 0.f &&
            std::any_of(events.begin(), events.end(), [](const sa::ZoneEvent &e) {
              return e.zone == "meadow" &&
                     e.kind == sa::ZoneEventKind::Exited;
            }),
        "exit lands when the fade finishes");

  // Footsteps: stride, variation, surfaces, teleports, air.
  Heard walk_heard;
  auto walker = make(walk_heard);
  walker.update(0.1f, {0, 0, 4});
  for (float x = 0.5f; x <= 10.f; x += 0.5f)
    walker.update(0.1f, {x, 0, 4});
  check(walker.steps_taken() == 4, "10m at a 2.2m stride is four steps");
  bool repeat = false;
  for (std::size_t i = 1; i < 3; i++)
    repeat |= walk_heard.plays[i].sound == walk_heard.plays[i - 1].sound;
  check(!repeat, "a variation never plays twice running");
  for (const auto &play : walk_heard.plays)
    check(play.pitch > 0.9f && play.pitch < 1.1f, "pitch stays in range");
  const int before = walker.steps_taken();
  walker.update(0.1f, {30, 0, 4});
  check(walker.steps_taken() == before, "a teleport isn't walking");
  for (float x = 30.5f; x <= 35.f; x += 0.5f)
    walker.update(0.1f, {x, 0, 4}, false);
  check(walker.steps_taken() == before, "airborne feet are quiet");

  // The recorded walk the screenshot draws, through a fresh ambience.
  Heard scene;
  auto level = make(scene);
  std::vector<Vec3> path;
  std::vector<std::map<std::string, float>> history;
  std::vector<std::string> entered;
  for (int i = 0; i <= 220; i++) {
    const float x = -4.f + 0.16f * static_cast<float>(i);
    const Vec3 at{x, 0, 4.f + 1.6f * std::sin(x * 0.28f)};
    path.push_back(at);
    for (const auto &e : level.update(0.1f, at))
      if (e.kind == sa::ZoneEventKind::Entered)
        entered.push_back(e.zone);
    history.push_back(scene.gains);
  }
  check(entered == std::vector<std::string>{"meadow", "stream", "village"},
        "zones enter in walking order");
  check(scene.plays.size() > 12, "the walk is full of footsteps");
  check(std::any_of(scene.plays.begin(), scene.plays.end(),
                    [](const Heard::Play &p) {
                      return p.sound.starts_with("step_wood");
                    }) &&
            std::any_of(scene.plays.begin(), scene.plays.end(),
                        [](const Heard::Play &p) {
                          return p.sound == "step_soft";
                        }),
        "bridge boards and the default surface both sound");
  float crossfade = 0.f;
  for (const auto &g : history)
    crossfade = std::max(crossfade, std::min(g.at("meadow"), g.at("stream")));
  check(crossfade > 0.1f, "meadow and stream really overlap mid-crossfade");
  std::printf("  audio log: %zu footsteps, captions:", scene.plays.size());
  for (const auto &c : scene.captions)
    std::printf(" %s", c.c_str());
  std::printf("\n  first steps:");
  for (std::size_t i = 0; i < std::min<std::size_t>(6, scene.plays.size()); i++)
    std::printf(" %s@%.2f", scene.plays[i].sound.c_str(),
                static_cast<double>(scene.plays[i].pitch));
  std::printf("\n");

  // Real sink, audio disabled: the loop becomes an ambient voice.
  sound_system::set_audio_enabled(false);
  sound_system::set_recording(true);
  sound_system::clear_play_log();
  auto &sounds = sound_system::SoundLibrary::get();
  sounds.add("stream_loop", SoundType{}, "ambience");
  sounds.add("step_grass_a", SoundType{});
  sa::Ambience real;
  real.sink = sa::sound_system_sink();
  real.surface_at = [](Vec3) { return std::string("grass"); };
  real.add_surface({.surface = "grass", .sounds = {"step_grass_a"}});
  real.add_zone({.name = "stream", .sound = "stream_loop", .center = {0, 0, 0},
                 .inner_radius = 3.f, .outer_radius = 10.f});
  sound_system::set_listener({{0, 0, 0}, {0, 0, -1}});
  real.update(0.5f, {0, 0, 0});
  for (float x = 0.5f; x <= 3.f; x += 0.5f)
    real.update(0.1f, {x, 0, 0});
  check(sound_system::expect_sound_played("stream_loop"),
        "real sink starts the zone loop as a voice");
  check(sound_system::expect_sound_played("step_grass_a"),
        "real sink plays footsteps through play_at");
  sound_system::set_recording(false);

  // Map on top, the recorded gains underneath.
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 960;
  cfg.height = 540;
  if (!graphics::init(cfg))
    return 1;
  const auto to_screen = [](Vec3 p) {
    return Vector2Type{70.f + (p.x + 6.f) * 22.f, 110.f + p.z * 16.f};
  };
  graphics::begin_frame();
  graphics::clear_background(Color{238, 234, 222, 255});
  raylib::DrawText("spatial_ambience: one walk, three zones", 24, 18, 20,
                   {40, 45, 40, 255});
  for (float x = -6.f; x < 34.f; x += 1.f) {
    const std::string ground = level.surface_at({x, 0, 4});
    const Color color = ground == "wood"    ? Color{70, 130, 180, 255}
                        : ground == "grass" ? Color{150, 185, 130, 255}
                        : ground == "gravel" ? Color{195, 185, 165, 255}
                                             : Color{225, 205, 160, 255};
    const Vector2Type at = to_screen({x, 0, -2});
    raylib::DrawRectangle(static_cast<int>(at.x), 58, 23, 250, color);
  }
  const Vector2Type bridge = to_screen({14, 0, 4});
  raylib::DrawRectangle(static_cast<int>(bridge.x), 150, 132, 46,
                        {150, 115, 80, 255});
  const std::map<std::string, Color> zone_colors{
      {"meadow", {70, 140, 80, 255}},
      {"stream", {50, 110, 190, 255}},
      {"village", {190, 110, 60, 255}}};
  const std::vector<sa::Zone> drawn_zones{
      {.name = "meadow", .center = {2, 0, 4}, .inner_radius = 4.f, .outer_radius = 12.f},
      {.name = "stream", .center = {17, 0, 4}, .inner_radius = 3.f, .outer_radius = 11.f},
      {.name = "village", .center = {27, 0, 4}, .inner_radius = 4.f, .outer_radius = 12.f}};
  for (const auto &z : drawn_zones) {
    const Vector2Type c = to_screen(z.center);
    // Ellipses because the map's x and z scales differ.
    raylib::DrawEllipseLines(static_cast<int>(c.x), static_cast<int>(c.y),
                             z.outer_radius * 22.f, z.outer_radius * 16.f,
                             zone_colors.at(z.name));
    raylib::DrawEllipseLines(static_cast<int>(c.x), static_cast<int>(c.y),
                             z.inner_radius * 22.f, z.inner_radius * 16.f,
                             zone_colors.at(z.name));
    raylib::DrawCircle(static_cast<int>(c.x), static_cast<int>(c.y), 5,
                       zone_colors.at(z.name));
    raylib::DrawText(z.name.c_str(), static_cast<int>(c.x) - 24,
                     static_cast<int>(c.y) - 92, 16, zone_colors.at(z.name));
  }
  for (std::size_t i = 1; i < path.size(); i++)
    raylib::DrawLineEx(to_screen(path[i - 1]), to_screen(path[i]), 2.5f,
                       {45, 45, 50, 255});
  for (const auto &play : scene.plays) {
    const Vector2Type at = to_screen(play.at);
    raylib::DrawCircle(static_cast<int>(at.x), static_cast<int>(at.y), 5,
                       {215, 80, 65, 255});
  }
  raylib::DrawText("red dots are footsteps on grass, gravel, bridge boards, sand",
                   24, 318, 16, {70, 70, 70, 255});
  raylib::DrawRectangle(70, 350, 820, 150, {35, 40, 45, 255});
  raylib::DrawText("zone gains from the same update", 84, 362, 16,
                   {220, 225, 220, 255});
  for (const auto &[name, color] : zone_colors)
    for (std::size_t i = 1; i < history.size(); i++) {
      const auto point = [&](std::size_t j) {
        return Vector2Type{70.f + 820.f * static_cast<float>(j) /
                                      static_cast<float>(history.size() - 1),
                           490.f - history[j].at(name) * 95.f};
      };
      raylib::DrawLineEx(point(i - 1), point(i), 2.5f, color);
    }
  graphics::end_frame();
  const auto capture =
      capture_render_texture_rgba(graphics::get_render_texture());
  check(capture.has_value(), "frame captures");
  if (capture) {
    int steps_px = 0, curves = 0, water = 0;
    for (int y = 0; y < capture->height; y++)
      for (int x = 0; x < capture->width; x++) {
        const std::size_t p =
            (static_cast<std::size_t>(y) * capture->width + x) * 4;
        const int r = capture->pixels[p], g = capture->pixels[p + 1];
        steps_px += y < 320 && r == 215 && g == 80;
        curves += y > 350 && ((r == 50 && g == 110) || (r == 70 && g == 140));
        water += y < 320 && r == 70 && g == 130;
      }
    check(steps_px > 300 && curves > 500 && water > 5000,
          "map, footsteps and gain curves drew");
  }
  if (argc > 2 && std::string(argv[1]) == "--shot")
    check(capture_render_texture(graphics::get_render_texture(), argv[2]),
          "screenshot writes");
  std::printf("%s: %d/%d checks passed\n", failures ? "FAIL" : "PASS",
              checks - failures, checks);
  return failures ? 1 : 0;
}

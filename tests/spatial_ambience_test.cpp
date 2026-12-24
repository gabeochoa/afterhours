#include <afterhours/src/plugins/spatial_ambience.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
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

int main() {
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

  // A full walk through three zones.
  Heard scene;
  auto level = make(scene);
  std::vector<std::map<std::string, float>> history;
  std::vector<std::string> entered;
  for (int i = 0; i <= 220; i++) {
    const float x = -4.f + 0.16f * static_cast<float>(i);
    const Vec3 at{x, 0, 4.f + 1.6f * std::sin(x * 0.28f)};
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

  // Real sink, audio disabled.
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

  std::printf("%s: %d/%d checks passed\n", failures ? "FAIL" : "PASS",
              checks - failures, checks);
  return failures ? 1 : 0;
}

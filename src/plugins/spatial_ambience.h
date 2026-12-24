#pragma once

// Footsteps that know what they're standing on, and ambience zones that
// crossfade by distance. The game supplies surfaces and zones; everything
// audible leaves through a sink, so a test can hear exactly what a player
// would without an audio device.
//
//   spatial_ambience::Ambience ambience;
//   ambience.sink = spatial_ambience::sound_system_sink();
//   ambience.surface_at = [&](Vec3 p) { return ground_under(p); };
//   ambience.add_surface({.surface = "gravel",
//                          .sounds = {"step_gravel_a", "step_gravel_b"}});
//   ambience.add_zone({.name = "stream", .sound = "stream_loop",
//                      .center = {8, 0, -4}, .inner_radius = 3.f,
//                      .outer_radius = 12.f, .caption = "[stream babbling]"});
//   ambience.update(dt, player_position, grounded);

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "math3d.h"
#include "sound_system.h"

namespace afterhours {
namespace spatial_ambience {

struct SurfaceProfile {
  std::string surface;              // "default" catches unknown ground
  std::vector<std::string> sounds;  // variations; one never plays twice running
  float volume = 1.f;
  float pitch_variation = 0.08f;
  std::string caption;
};

struct Zone {
  std::string name;
  std::string sound;
  Vec3 center{};
  float inner_radius = 3.f;  // full volume inside this
  float outer_radius = 12.f; // silent past this
  float volume = 1.f;
  std::string caption;
  float caption_priority = 0.4f;
};

enum class ZoneEventKind { Entered, Exited };

struct ZoneEvent {
  std::string zone;
  ZoneEventKind kind;
};

struct Sink {
  std::function<void(std::string_view sound, float volume, float pitch,
                     Vec3 position)>
      play;
  // Called every update with the zone's current gain, 0 included, so the
  // sink decides when a loop starts and stops.
  std::function<void(const Zone &zone, float gain)> loop;
};

// Channel, text, position, seconds, priority: the shape a caption queue
// wants, without this header depending on one.
using CaptionHook = std::function<void(std::string_view channel,
                                       std::string_view text,
                                       std::optional<Vec3> position,
                                       float duration, float priority)>;

struct Config {
  float stride = 2.2f;            // metres between footsteps
  float fade_in_per_second = 4.f; // temporal smoothing over the spatial curve
  float fade_out_per_second = 2.5f;
  float teleport_distance = 2.f;  // a bigger jump in one update isn't walking
  float audible_gain = 0.16f;     // a zone captions itself past this
  float caption_repeat = 3.f;     // seconds between footstep captions
};

struct Ambience {
  Config config;
  Sink sink;
  CaptionHook caption_hook;
  std::function<std::string(Vec3 position)> surface_at;

  explicit Ambience(std::uint32_t seed = 1) : rng(seed) {}

  void add_surface(SurfaceProfile profile) {
    surfaces[profile.surface] = std::move(profile);
  }

  void add_zone(Zone zone) { zones.push_back({std::move(zone)}); }

  [[nodiscard]] float zone_gain(std::string_view name) const {
    for (const auto &zone : zones)
      if (zone.zone.name == name)
        return zone.gain;
    return 0.f;
  }

  [[nodiscard]] int steps_taken() const { return steps; }
  [[nodiscard]] const std::string &last_surface() const { return surface; }

  // Smoothstep between the radii: a linear ramp is audible as a corner at
  // both ends, which is why cartographer's water used this curve too.
  [[nodiscard]] static float spatial_gain(const Zone &zone, Vec3 listener) {
    const float distance = vector3_distance(zone.center, listener);
    if (distance <= zone.inner_radius)
      return zone.volume;
    if (distance >= zone.outer_radius || zone.outer_radius <= zone.inner_radius)
      return 0.f;
    const float t = (zone.outer_radius - distance) /
                    (zone.outer_radius - zone.inner_radius);
    return zone.volume * t * t * (3.f - 2.f * t);
  }

  std::vector<ZoneEvent> update(float dt, Vec3 listener, bool grounded = true) {
    elapsed += dt;
    std::vector<ZoneEvent> events;
    for (auto &state : zones) {
      const float target = spatial_gain(state.zone, listener);
      const float rate =
          target > state.gain ? config.fade_in_per_second
                              : config.fade_out_per_second;
      const float before = state.gain;
      state.gain = target > state.gain
                       ? std::min(target, state.gain + rate * dt)
                       : std::max(target, state.gain - rate * dt);
      if (!state.inside && target > 0.f) {
        state.inside = true;
        events.push_back({state.zone.name, ZoneEventKind::Entered});
      } else if (state.inside && target == 0.f && state.gain == 0.f) {
        state.inside = false;
        events.push_back({state.zone.name, ZoneEventKind::Exited});
      }
      // Caption on becoming audible rather than every frame, or a merging
      // caption queue would count the stream into the hundreds.
      if (caption_hook && !state.zone.caption.empty() &&
          before < config.audible_gain && state.gain >= config.audible_gain)
        caption_hook(state.zone.name, state.zone.caption, state.zone.center,
                     2.6f, state.zone.caption_priority);
      if (sink.loop)
        sink.loop(state.zone, state.gain);
    }
    walk(listener, grounded);
    return events;
  }

private:
  struct ZoneState {
    Zone zone;
    float gain = 0.f;
    bool inside = false;
  };

  std::map<std::string, SurfaceProfile> surfaces;
  std::vector<ZoneState> zones;
  std::mt19937 rng;
  std::optional<Vec3> last_position;
  float stride_progress = 0.f;
  float elapsed = 0.f;
  float last_step_caption = -1e9f;
  int steps = 0;
  std::string surface;
  std::map<std::string, std::size_t> last_variation;

  void walk(Vec3 listener, bool grounded) {
    if (!last_position) {
      last_position = listener;
      return;
    }
    const float dx = listener.x - last_position->x;
    const float dz = listener.z - last_position->z;
    last_position = listener;
    const float moved = std::sqrt(dx * dx + dz * dz);
    if (moved > config.teleport_distance) {
      stride_progress = 0.f;
      return;
    }
    if (!grounded || config.stride <= 0.f)
      return;
    stride_progress += moved;
    // A fast frame can owe more than one step; cap the catch-up so a hitch
    // doesn't turn into a drumroll.
    for (int i = 0; i < 3 && stride_progress >= config.stride; i++) {
      stride_progress -= config.stride;
      step(listener);
    }
    stride_progress = std::min(stride_progress, config.stride);
  }

  void step(Vec3 listener) {
    steps++;
    surface = surface_at ? surface_at(listener) : "";
    auto it = surfaces.find(surface);
    if (it == surfaces.end())
      it = surfaces.find("default");
    if (it == surfaces.end() || it->second.sounds.empty())
      return;
    const SurfaceProfile &profile = it->second;
    std::size_t pick = rng() % profile.sounds.size();
    if (profile.sounds.size() > 1 && last_variation.contains(it->first) &&
        pick == last_variation[it->first])
      pick = (pick + 1 + rng() % (profile.sounds.size() - 1)) %
             profile.sounds.size();
    last_variation[it->first] = pick;
    const float pitch =
        1.f + std::uniform_real_distribution<float>(-profile.pitch_variation,
                                                    profile.pitch_variation)(rng);
    if (sink.play)
      sink.play(profile.sounds[pick], profile.volume, pitch, listener);
    if (caption_hook && !profile.caption.empty() &&
        elapsed - last_step_caption >= config.caption_repeat) {
      last_step_caption = elapsed;
      caption_hook("footsteps", profile.caption, std::nullopt, 2.f, 0.8f);
    }
  }
};

// The real sink. Zone loops are ambient voices whose attenuation is the
// gain this header computed, so buses, master volume and pan still belong
// to sound_system; a loop starts when its zone becomes audible and stops
// when the fade reaches zero.
inline Sink sound_system_sink() {
  struct Loop {
    sound_system::VoiceHandle voice;
    std::shared_ptr<float> gain = std::make_shared<float>(0.f);
  };
  auto loops = std::make_shared<std::map<std::string, Loop>>();
  Sink sink;
  sink.play = [](std::string_view sound, float volume, float pitch, Vec3 at) {
    sound_system::play_at(std::string(sound).c_str(), at, volume, 50.f, pitch);
  };
  sink.loop = [loops](const Zone &zone, float gain) {
    Loop &loop = (*loops)[zone.name];
    *loop.gain = gain;
    if (gain <= 0.f) {
      loop.voice.stop();
      loop.voice = {};
      return;
    }
    if (loop.voice.valid())
      return;
    sound_system::VoiceConfig config;
    auto held = loop.gain;
    config.attenuation = [held](float, float, float) { return *held; };
    loop.voice = sound_system::start_ambient_loop(zone.sound.c_str(),
                                                  zone.center, config);
  };
  return sink;
}

} // namespace spatial_ambience
} // namespace afterhours

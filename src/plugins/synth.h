#pragma once

// Procedural SFX as mono float samples, with no audio device involved.
// `synth::beep` in audio_helpers.h covers a plain tone you play directly;
// this header is for sounds a game registers with the sound library, plus
// the limiter that keeps rapid actions from stacking into noise.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace afterhours::synth {

constexpr int SAMPLE_RATE = 44100;
constexpr float PI_F = 3.14159265358979323846f;

// C-major pentatonic, C5 up to C6.
inline constexpr std::array<float, 6> PENTATONIC = {
    523.25f, 587.33f, 659.25f, 783.99f, 880.00f, 1046.50f};

inline bool usable(float value) { return std::isfinite(value) && value > 0.f; }

inline size_t frames_for(float seconds, int sample_rate) {
  return usable(seconds) && sample_rate > 0
             ? static_cast<size_t>(seconds * static_cast<float>(sample_rate))
             : 0;
}

// A sine tap with an exponential decay: clicks, thuds, denials. There's no
// attack ramp, which is what makes a short one read as a tap.
inline std::vector<float> tone(float freq, float seconds, float decay = 25.f,
                               int sample_rate = SAMPLE_RATE) {
  const size_t frames = frames_for(seconds, sample_rate);
  if (!usable(freq) || frames == 0)
    return {};
  std::vector<float> out(frames);
  for (size_t i = 0; i < frames; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(sample_rate);
    out[i] = std::sin(2.f * PI_F * freq * t) * std::exp(-t * decay) * 0.4f;
  }
  return out;
}

// Sine plus a little triangle, quick attack, long decay.
inline std::vector<float> pluck(float freq, float seconds = 0.4f,
                                int sample_rate = SAMPLE_RATE) {
  const size_t frames = frames_for(seconds, sample_rate);
  if (!usable(freq) || frames == 0)
    return {};
  std::vector<float> out(frames);
  for (size_t i = 0; i < frames; ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(sample_rate);
    const float env =
        std::exp(-t * 9.f) *
        std::min(1.f, static_cast<float>(i) / (sample_rate * 0.005f));
    const float phase = 2.f * PI_F * freq * t;
    const float triangle = 2.f / PI_F * std::asin(std::sin(phase));
    out[i] = (std::sin(phase) * 0.7f + triangle * 0.3f) * env * 0.5f;
  }
  return out;
}

// Low-passed noise under a sine hump: rustles, whooshes, hits. `smoothing`
// runs 0 (dark) to 1 (raw white noise).
inline std::vector<float> noise_burst(float seconds = 0.09f,
                                      std::uint32_t seed = 22222,
                                      float smoothing = 0.25f,
                                      int sample_rate = SAMPLE_RATE) {
  const size_t frames = frames_for(seconds, sample_rate);
  if (frames == 0)
    return {};
  const float amount =
      std::isfinite(smoothing) ? std::clamp(smoothing, 0.f, 1.f) : 0.25f;
  std::vector<float> out(frames);
  std::uint32_t state = seed ? seed : 22222u;
  float low = 0.f;
  for (size_t i = 0; i < frames; ++i) {
    state = state * 1664525u + 1013904223u;
    // Bipolar. The donor took state>>9 as a signed int, which is never
    // negative, so its rustle sat on a DC hump instead of crossing zero.
    const float noise =
        static_cast<float>(state >> 9) / 4194304.f - 1.f;
    low += amount * (noise - low);
    const float t = static_cast<float>(i) / static_cast<float>(frames);
    out[i] = low * std::sin(t * PI_F) * 0.5f;
  }
  return out;
}

struct Note {
  float freq;
  float start = 0.f;
};

// Notes at their own start times, each decaying. One function covers a
// stinger, a ding (same start), and a win fanfare, so there's no separate
// preset per shape.
inline std::vector<float> melody(std::span<const Note> notes, float seconds,
                                 float decay = 5.f, float gain = 0.3f,
                                 int sample_rate = SAMPLE_RATE) {
  const size_t frames = frames_for(seconds, sample_rate);
  if (frames == 0 || notes.empty())
    return {};
  std::vector<float> out(frames, 0.f);
  bool any = false;
  for (const Note &note : notes) {
    if (!usable(note.freq) || !std::isfinite(note.start) || note.start < 0.f)
      continue;
    any = true;
    const size_t start = frames_for(note.start, sample_rate);
    for (size_t i = start; i < frames; ++i) {
      const float t =
          static_cast<float>(i - start) / static_cast<float>(sample_rate);
      const float env = std::exp(-t * decay) * std::min(1.f, t / 0.01f);
      out[i] += std::sin(2.f * PI_F * note.freq * t) * env * gain;
    }
  }
  if (!any)
    return {};
  float peak = 0.f;
  for (float v : out)
    peak = std::max(peak, std::fabs(v));
  if (peak > 0.9f)
    for (float &v : out)
      v *= 0.9f / peak; // scale down; hard clamping here would be clipping
  return out;
}

inline std::vector<float> arpeggio(std::span<const float> freqs,
                                   float spacing = 0.07f,
                                   float seconds = 0.6f, float decay = 5.f,
                                   float gain = 0.3f,
                                   int sample_rate = SAMPLE_RATE) {
  std::vector<Note> notes;
  notes.reserve(freqs.size());
  for (size_t i = 0; i < freqs.size(); ++i)
    notes.push_back({freqs[i], spacing * static_cast<float>(i)});
  return melody(notes, seconds, decay, gain, sample_rate);
}

// Caps how often one sound fires. Pure: tick it with frame dt and it needs
// no clock, so a test can prove the cap exactly.
struct RateLimiter {
  float interval = 1.f / 12.f;
  float cooldown = 0.f;
  long played = 0;

  void tick(float dt) {
    if (!std::isfinite(dt) || dt <= 0.f)
      return;
    cooldown -= dt;
    // 1/12 minus five lots of 1/60 leaves 4e-9, which would quietly
    // turn a 12/s cap into 10/s at 60fps.
    if (std::fabs(cooldown) < 1e-6f)
      cooldown = 0.f;
  }
  bool try_fire() {
    if (cooldown > 0.f)
      return false;
    cooldown = interval;
    ++played;
    return true;
  }
};

// Rapid actions walk up the scale and a pause resets to the root, so a
// harvest sweep sounds like a run of notes instead of one note hammered.
struct ScaleLadder {
  RateLimiter limiter{};
  float reset_after = 1.5f;
  int scale_size = static_cast<int>(PENTATONIC.size());
  float idle_time = 0.f;
  int note_index = 0;

  void tick(float dt) {
    if (!std::isfinite(dt) || dt <= 0.f)
      return;
    limiter.tick(dt);
    idle_time += dt;
    if (idle_time > reset_after)
      note_index = 0;
  }
  // The scale index to play, or -1 when the limiter says no.
  int try_next() {
    if (scale_size <= 0 || !limiter.try_fire())
      return -1;
    idle_time = 0.f;
    const int note = note_index % scale_size;
    note_index = (note + 1) % scale_size;
    return note;
  }
};

} // namespace afterhours::synth

#pragma once

// A null audio device that renders exactly the blocks you pull.
//
// Headless tests had two choices before this: open real Core Audio and
// wait for callbacks, or bypass Afterhours and prove samples on their
// own. Neither says whether the integrated path mixed what the game
// asked for. This device owns decoded voices and callback streams and
// mixes them when render() is called, so a 512-frame block is 512
// frames every time and there's no thread to race.
//
// It isn't a recording of what a real device would sound like. The
// mixer is deliberately plain: linear resampling for decoded voices,
// a balance pan that doesn't attenuate the centre, no filters, and a
// hard clamp after the master gain. What it proves is routing, timing,
// gains, looping, and callback userdata -- the parts a game controls.
// Device latency, resampler quality, and speakers stay unproven, and
// a test that claims otherwise is lying with better numbers.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>
#include <vector>

namespace afterhours::null_audio {

// Interleaved float, frames*channels long. Fill every sample: the
// buffer arrives zeroed, but a callback that leaves a hole shouldn't
// get to call the hole silence it chose.
using Fill = std::function<void(float *interleaved, int frames, int channels)>;

struct Device {
  int sample_rate = 48000;
  int channels = 2; // 1 or 2
  float master_volume = 1.f;
  std::uint64_t frames_rendered = 0;

  Device() = default;
  Device(int rate, int channel_count)
      : sample_rate(rate), channels(channel_count) {}

  bool valid() const {
    return sample_rate > 0 && (channels == 1 || channels == 2);
  }

  // Voices are ids rather than pointers because the C boundary holds
  // them and a removed voice has to fail checks, not dangle.
  std::uint64_t add_voice(std::vector<float> samples, int rate,
                          int channel_count, bool loop) {
    if (samples.empty() || rate <= 0 || channel_count <= 0 ||
        channel_count > 2 || samples.size() % channel_count)
      return 0;
    Voice voice;
    voice.samples = std::move(samples);
    voice.sample_rate = rate;
    voice.channels = channel_count;
    voice.loop = loop;
    return store(std::move(voice));
  }

  // Streams aren't resampled. A stream at another rate would need the
  // device to ask its callback for a shifting number of frames, which
  // is a real device's job; the facade refuses the mismatch instead
  // of quietly playing it at the wrong speed.
  std::uint64_t add_stream(int channel_count, Fill fill) {
    if (!fill || channel_count <= 0 || channel_count > 2)
      return 0;
    Voice voice;
    voice.sample_rate = sample_rate;
    voice.channels = channel_count;
    voice.fill = std::move(fill);
    return store(std::move(voice));
  }

  bool remove(std::uint64_t id) { return voices.erase(id) > 0; }
  bool exists(std::uint64_t id) const { return voices.contains(id); }

  bool play(std::uint64_t id) {
    Voice *voice = find(id);
    if (!voice)
      return false;
    // Sounds restart, the way the real backend's play does. A paused
    // voice resumes through resume(), not by losing its place here
    // unless the caller asked to play it again.
    if (!voice->fill)
      voice->position = 0;
    voice->playing = true;
    voice->paused = false;
    return true;
  }
  bool stop(std::uint64_t id) {
    Voice *voice = find(id);
    if (!voice)
      return false;
    voice->playing = false;
    voice->paused = false;
    voice->position = 0;
    return true;
  }
  bool pause(std::uint64_t id) {
    Voice *voice = find(id);
    if (!voice || !voice->playing)
      return voice != nullptr;
    voice->paused = true;
    return true;
  }
  bool resume(std::uint64_t id) {
    Voice *voice = find(id);
    if (!voice)
      return false;
    voice->paused = false;
    return true;
  }
  bool is_playing(std::uint64_t id) const {
    const Voice *voice = find(id);
    return voice && voice->playing && !voice->paused;
  }

  bool set_volume(std::uint64_t id, float volume) {
    Voice *voice = find(id);
    if (!voice)
      return false;
    voice->volume = volume;
    return true;
  }
  bool set_pitch(std::uint64_t id, float pitch) {
    Voice *voice = find(id);
    if (!voice || voice->fill)
      return false; // callbacks aren't resampled
    voice->pitch = pitch;
    return true;
  }
  // Logical pan, as the sound system defines it: 0 left, 1 right.
  bool set_pan(std::uint64_t id, float pan) {
    Voice *voice = find(id);
    if (!voice)
      return false;
    voice->pan = std::clamp(pan, 0.f, 1.f);
    return true;
  }
  bool set_loop(std::uint64_t id, bool loop) {
    Voice *voice = find(id);
    if (!voice || voice->fill)
      return false;
    voice->loop = loop;
    return true;
  }

  double length_seconds(std::uint64_t id) const {
    const Voice *voice = find(id);
    if (!voice || voice->fill)
      return 0;
    return static_cast<double>(voice->samples.size() / voice->channels) /
           voice->sample_rate;
  }
  double position_seconds(std::uint64_t id) const {
    const Voice *voice = find(id);
    return voice && !voice->fill ? voice->position / voice->sample_rate : 0;
  }
  bool seek(std::uint64_t id, double seconds) {
    Voice *voice = find(id);
    if (!voice || voice->fill || !std::isfinite(seconds) || seconds < 0)
      return false;
    const double total =
        static_cast<double>(voice->samples.size() / voice->channels);
    voice->position = std::min(seconds * voice->sample_rate, total);
    return true;
  }

  // One block. Voices mix in id order, which matters only because
  // float addition isn't associative and a deterministic device
  // shouldn't change its answer when a hash map rehashes.
  void render(float *out, int frames) {
    if (!out || frames <= 0 || !valid())
      return;
    std::fill(out, out + static_cast<size_t>(frames) * channels, 0.f);
    for (auto &[id, voice] : voices) {
      (void)id;
      if (voice.fill)
        mix_stream(voice, out, frames);
      else
        mix_voice(voice, out, frames);
    }
    for (size_t i = 0; i < static_cast<size_t>(frames) * channels; i++)
      out[i] = std::clamp(out[i] * master_volume, -1.f, 1.f);
    frames_rendered += static_cast<std::uint64_t>(frames);
  }

private:
  struct Voice {
    std::vector<float> samples;
    Fill fill;
    int sample_rate = 48000;
    int channels = 1;
    double position = 0;
    bool playing = false;
    bool paused = false;
    bool loop = false;
    float volume = 1.f;
    float pitch = 1.f;
    float pan = 0.5f;
  };

  std::map<std::uint64_t, Voice> voices;
  std::uint64_t next_id = 1;

  std::uint64_t store(Voice voice) {
    const std::uint64_t id = next_id++;
    voices.emplace(id, std::move(voice));
    return id;
  }
  Voice *find(std::uint64_t id) {
    const auto it = voices.find(id);
    return it == voices.end() ? nullptr : &it->second;
  }
  const Voice *find(std::uint64_t id) const {
    const auto it = voices.find(id);
    return it == voices.end() ? nullptr : &it->second;
  }

  void add_frame(float *out, int frame, float left, float right,
                 const Voice &voice) const {
    if (channels == 1) {
      out[frame] += (left + right) * 0.5f * voice.volume;
      return;
    }
    const float gain_left = std::min(1.f, 2.f * (1.f - voice.pan));
    const float gain_right = std::min(1.f, 2.f * voice.pan);
    out[frame * 2] += left * gain_left * voice.volume;
    out[frame * 2 + 1] += right * gain_right * voice.volume;
  }

  void mix_voice(Voice &voice, float *out, int frames) {
    if (!voice.playing || voice.paused || voice.samples.empty())
      return;
    const double total =
        static_cast<double>(voice.samples.size() / voice.channels);
    const double step =
        static_cast<double>(voice.sample_rate) / sample_rate * voice.pitch;
    for (int i = 0; i < frames; i++) {
      if (voice.position >= total) {
        if (!voice.loop) {
          voice.playing = false;
          voice.position = total;
          break;
        }
        voice.position = std::fmod(voice.position, total);
      }
      const int index = static_cast<int>(voice.position);
      const float frac = static_cast<float>(voice.position - index);
      const int next = voice.loop
                           ? static_cast<int>(std::fmod(index + 1.0, total))
                           : std::min(index + 1, static_cast<int>(total) - 1);
      const auto sample = [&](int channel) {
        const int c = std::min(channel, voice.channels - 1);
        return voice.samples[index * voice.channels + c] * (1.f - frac) +
               voice.samples[next * voice.channels + c] * frac;
      };
      add_frame(out, i, sample(0), sample(1), voice);
      voice.position += step;
    }
  }

  void mix_stream(Voice &voice, float *out, int frames) {
    if (!voice.playing || voice.paused)
      return;
    std::vector<float> block(static_cast<size_t>(frames) * voice.channels,
                             0.f);
    voice.fill(block.data(), frames, voice.channels);
    for (int i = 0; i < frames; i++) {
      const float left = block[i * voice.channels];
      const float right =
          voice.channels > 1 ? block[i * voice.channels + 1] : left;
      add_frame(out, i, left, right, voice);
    }
  }
};

} // namespace afterhours::null_audio

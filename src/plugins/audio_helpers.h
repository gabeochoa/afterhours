#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "../developer.h"
#ifdef AFTER_HOURS_SOKOL
#include <sokol/sokol_audio.h>
#include <stb/dr_mp3.h>
#define STB_VORBIS_HEADER_ONLY
#include <stb/stb_vorbis.h>
#undef STB_VORBIS_HEADER_ONLY
#endif
#include "../logging.h"
#include "mixed_audio_capture.h"
#include "sound_playhead.h"
#include "../warn_once.h"

namespace afterhours {

#ifdef AFTER_HOURS_USE_RAYLIB
using SoundType = raylib::Sound;
using MusicType = raylib::Music;
using WaveType = raylib::Wave;

inline void InitAudioDevice() { raylib::InitAudioDevice(); }
inline void CloseAudioDevice() { raylib::CloseAudioDevice(); }
inline bool IsAudioDeviceReady() { return raylib::IsAudioDeviceReady(); }
inline void SetMasterVolume(float volume) { raylib::SetMasterVolume(volume); }
inline float GetMasterVolume() { return raylib::GetMasterVolume(); }
inline void SetAudioStreamBufferSizeDefault(int size) {
  raylib::SetAudioStreamBufferSizeDefault(size);
}

// Raylib exposes no Sound playhead, so ours is bookkeeping over the
// calls below, keyed by the sound's audio buffer -- the one stable
// identity a Sound value carries (aliases get their own buffer, test
// doubles with a null buffer are simply not tracked). See
// sound_playhead.h for what that can and cannot promise.
inline SoundPlayheads &sound_playheads() {
  static SoundPlayheads playheads;
  return playheads;
}
inline float GetSoundTimeLength(raylib::Sound sound) {
  return sound.stream.sampleRate > 0
             ? static_cast<float>(sound.frameCount) /
                   static_cast<float>(sound.stream.sampleRate)
             : 0.f;
}
inline float GetSoundTimePlayed(raylib::Sound sound) {
  return static_cast<float>(sound_playheads().position(sound.stream.buffer));
}
inline void PlaySound(raylib::Sound sound) {
  raylib::PlaySound(sound);
  sound_playheads().play(sound.stream.buffer, GetSoundTimeLength(sound));
}
inline void StopSound(raylib::Sound sound) {
  raylib::StopSound(sound);
  sound_playheads().stop(sound.stream.buffer);
}
inline void PauseSound(raylib::Sound sound) {
  raylib::PauseSound(sound);
  sound_playheads().pause(sound.stream.buffer);
}
inline void ResumeSound(raylib::Sound sound) {
  raylib::ResumeSound(sound);
  sound_playheads().resume(sound.stream.buffer);
}
inline void SetSoundPitch(raylib::Sound sound, float pitch) {
  raylib::SetSoundPitch(sound, pitch);
  sound_playheads().set_pitch(sound.stream.buffer, pitch);
}
inline void SetSoundPan(raylib::Sound sound, float pan) {
  raylib::SetSoundPan(sound, pan);
}
inline bool IsSoundPlaying(raylib::Sound sound) {
  return raylib::IsSoundPlaying(sound);
}
inline void SetSoundVolume(raylib::Sound sound, float volume) {
  raylib::SetSoundVolume(sound, volume);
}
inline void UnloadSound(raylib::Sound sound) {
  // Before raylib frees the buffer the playhead is keyed by: a later
  // sound allocated at the same address must not inherit this position.
  sound_playheads().forget(sound.stream.buffer);
  raylib::UnloadSound(sound);
}
inline raylib::Sound LoadSound(const char *filename) {
  return raylib::LoadSound(filename);
}
inline raylib::Sound LoadSoundFromWave(raylib::Wave wave) {
  return raylib::LoadSoundFromWave(wave);
}
inline SoundType LoadSoundAlias(SoundType source) {
  return raylib::LoadSoundAlias(source);
}
inline void UnloadSoundAlias(SoundType alias) {
  sound_playheads().forget(alias.stream.buffer);
  raylib::UnloadSoundAlias(alias);
}

inline raylib::Wave LoadWave(const char *filename) {
  return raylib::LoadWave(filename);
}
inline void UnloadWave(raylib::Wave wave) { raylib::UnloadWave(wave); }
inline bool ExportWave(raylib::Wave wave, const char *path) {
  return raylib::ExportWave(wave, path);
}

inline void PlayMusicStream(raylib::Music music) {
  raylib::PlayMusicStream(music);
}
inline void StopMusicStream(raylib::Music music) {
  raylib::StopMusicStream(music);
}
inline bool IsMusicStreamPlaying(raylib::Music music) {
  return raylib::IsMusicStreamPlaying(music);
}
inline void UpdateMusicStream(raylib::Music music) {
  raylib::UpdateMusicStream(music);
}
inline void SetMusicVolume(raylib::Music music, float volume) {
  raylib::SetMusicVolume(music, volume);
}

inline void PauseMusicStream(raylib::Music music) {
  raylib::PauseMusicStream(music);
}

inline void ResumeMusicStream(raylib::Music music) {
  raylib::ResumeMusicStream(music);
}

inline void SetMusicPitch(raylib::Music music, float pitch) {
  raylib::SetMusicPitch(music, pitch);
}

inline void SetMusicPan(raylib::Music music, float pan) {
  raylib::SetMusicPan(music, pan);
}

inline float GetMusicTimePlayed(raylib::Music music) {
  return raylib::GetMusicTimePlayed(music);
}

inline float GetMusicTimeLength(raylib::Music music) {
  return raylib::GetMusicTimeLength(music);
}

inline void SeekMusicStream(raylib::Music music, float position) {
  raylib::SeekMusicStream(music, position);
}

inline void UnloadMusicStream(raylib::Music music) {
  raylib::UnloadMusicStream(music);
}
inline raylib::Music LoadMusicStream(const char *filename) {
  return raylib::LoadMusicStream(filename);
}
inline raylib::Music LoadMusicStreamFromMemory(
    const char *fileType, std::span<const std::uint8_t> data) {
  return raylib::LoadMusicStreamFromMemory(
      fileType, data.data(), static_cast<int>(data.size()));
}

using AudioStreamType = raylib::AudioStream;
// Fill callback: buffer is interleaved 32-bit float, frames*channels long.
using StreamFillCallback = raylib::AudioCallback;

inline AudioStreamType LoadAudioStream(unsigned int sample_rate,
                                       unsigned int sample_size,
                                       unsigned int channels) {
  return raylib::LoadAudioStream(sample_rate, sample_size, channels);
}
inline bool IsAudioStreamValid(AudioStreamType stream) {
  return raylib::IsAudioStreamValid(stream);
}
inline void UnloadAudioStream(AudioStreamType stream) {
  raylib::UnloadAudioStream(stream);
}
inline void PlayAudioStream(AudioStreamType stream) {
  raylib::PlayAudioStream(stream);
}
inline void PauseAudioStream(AudioStreamType stream) {
  raylib::PauseAudioStream(stream);
}
inline void ResumeAudioStream(AudioStreamType stream) {
  raylib::ResumeAudioStream(stream);
}
inline void StopAudioStream(AudioStreamType stream) {
  raylib::StopAudioStream(stream);
}
inline bool IsAudioStreamPlaying(AudioStreamType stream) {
  return raylib::IsAudioStreamPlaying(stream);
}
inline void SetAudioStreamCallback(AudioStreamType stream,
                                   StreamFillCallback callback) {
  raylib::SetAudioStreamCallback(stream, callback);
}
inline void SetAudioStreamVolume(AudioStreamType stream, float volume) {
  raylib::SetAudioStreamVolume(stream, volume);
}
inline void SetAudioStreamPitch(AudioStreamType stream, float pitch) {
  raylib::SetAudioStreamPitch(stream, pitch);
}
inline void SetAudioStreamPan(AudioStreamType stream, float pan) {
  raylib::SetAudioStreamPan(stream, pan);
}
using AudioProcessor = raylib::AudioCallback;
inline void AttachAudioMixedProcessor(AudioProcessor processor) {
  raylib::AttachAudioMixedProcessor(processor);
}
inline void DetachAudioMixedProcessor(AudioProcessor processor) {
  raylib::DetachAudioMixedProcessor(processor);
}

// RAII raw stream; format is fixed at creation. No non-raylib version:
// raylib has no userdata for the callback, so it must be a plain function.
class AudioStream {
 public:
  AudioStream() = default;
  AudioStream(int sample_rate, int channels, StreamFillCallback fill) {
    open(sample_rate, channels, fill);
  }
  ~AudioStream() { close(); }
  AudioStream(const AudioStream &) = delete;
  AudioStream &operator=(const AudioStream &) = delete;
  AudioStream(AudioStream &&other) noexcept : stream_(other.stream_) {
    other.stream_ = AudioStreamType{};
  }
  AudioStream &operator=(AudioStream &&other) noexcept {
    if (this != &other) {
      close();
      stream_ = other.stream_;
      other.stream_ = AudioStreamType{};
    }
    return *this;
  }

  bool open(int sample_rate, int channels, StreamFillCallback fill) {
    close();
    if (sample_rate <= 0 || channels <= 0 || fill == nullptr) return false;
    stream_ = raylib::LoadAudioStream(
        static_cast<unsigned int>(sample_rate), 32,
        static_cast<unsigned int>(channels));
    if (!raylib::IsAudioStreamValid(stream_)) {
      stream_ = AudioStreamType{};
      return false;
    }
    raylib::SetAudioStreamCallback(stream_, fill);
    return true;
  }
  void close() {
    if (!valid()) return;
    raylib::StopAudioStream(stream_);
    raylib::UnloadAudioStream(stream_);
    stream_ = AudioStreamType{};
  }
  [[nodiscard]] bool valid() const {
    return stream_.buffer != nullptr && raylib::IsAudioStreamValid(stream_);
  }
  void start() {
    if (valid()) raylib::PlayAudioStream(stream_);
  }
  void pause() {
    if (valid()) raylib::PauseAudioStream(stream_);
  }
  void resume() {
    if (valid()) raylib::ResumeAudioStream(stream_);
  }
  void stop() {
    if (valid()) raylib::StopAudioStream(stream_);
  }
  [[nodiscard]] bool is_playing() const {
    return valid() && raylib::IsAudioStreamPlaying(stream_);
  }
  [[nodiscard]] int sample_rate() const {
    return static_cast<int>(stream_.sampleRate);
  }
  [[nodiscard]] int channels() const {
    return static_cast<int>(stream_.channels);
  }
  [[nodiscard]] AudioStreamType native() const { return stream_; }

 private:
  AudioStreamType stream_{};
};
#elif defined(AFTER_HOURS_SOKOL)
// Sokol audio engine over sokol_audio: decoded sounds/music mix in the
// saudio stream callback; callback streams fill through the same mixer.
// Decoders: WAV (in-tree parser), OGG (stb_vorbis), MP3 (dr_mp3).

struct SoundType {
  std::uint32_t id = 0;
};
struct MusicType {
  std::uint32_t id = 0;
  bool looping = true;
};
struct WaveType {
  unsigned int frameCount = 0;
  unsigned int sampleRate = 0;
  unsigned int sampleSize = 0;
  unsigned int channels = 0;
  std::vector<float> samples; // interleaved float32
};

using AudioStreamType = struct AudioStreamHandle {
  std::uint32_t id = 0;
};
using StreamFillCallback = void (*)(void *buffer, unsigned int frames);
using AudioProcessor = void (*)(void *buffer, unsigned int frames);

namespace audio_detail {

struct DecodedAudio {
  std::vector<float> samples; // interleaved
  int sample_rate = 44100;
  int channels = 1;
};

struct Voice {
  std::shared_ptr<DecodedAudio> audio;
  double pos = 0;
  bool playing = false;
  bool paused = false;
  bool loop = false;
  float volume = 1.f;
  float pan = 0.5f;
  float pitch = 1.f;
};

struct StreamState {
  int sample_rate = 44100;
  int channels = 1;
  StreamFillCallback callback = nullptr;
  bool playing = false;
  bool paused = false;
  float volume = 1.f;
  float pan = 0.5f;
  float pitch = 1.f;
};

struct Engine {
  std::mutex mutex;
  std::unordered_map<std::uint32_t, Voice> sounds;
  std::unordered_map<std::uint32_t, Voice> music;
  std::unordered_map<std::uint32_t, StreamState> streams;
  std::uint32_t next_id = 1;
  float master_volume = 1.f;
  int buffer_frames = 4096;
  AudioProcessor mixed_processor = nullptr;
  bool device_ready = false;
  // Cached at setup: saudio_sample_rate() asserts setup_called, which
  // the audio thread can race during saudio_setup itself.
  int device_rate = 44100;
};

inline Engine &engine() {
  static Engine e;
  return e;
}

inline void mix_voice(Voice &v, float *out, int frames, int device_rate) {
  if (!v.playing || v.paused || !v.audio || v.audio->samples.empty())
    return;
  const int ch = v.audio->channels;
  const double step =
      static_cast<double>(v.audio->sample_rate) / device_rate * v.pitch;
  const double total = static_cast<double>(v.audio->samples.size() / ch);
  const float gl = std::cos(v.pan * PI * 0.5f) * v.volume;
  const float gr = std::sin(v.pan * PI * 0.5f) * v.volume;
  for (int i = 0; i < frames; i++) {
    if (v.pos >= total) {
      if (v.loop) {
        v.pos = std::fmod(v.pos, total);
      } else {
        v.playing = false;
        break;
      }
    }
    const int idx = static_cast<int>(v.pos);
    const float frac = static_cast<float>(v.pos - idx);
    const int idx1 = std::min(idx + 1, static_cast<int>(total) - 1);
    float l = 0, r = 0;
    if (ch == 1) {
      l = r = v.audio->samples[idx] * (1 - frac) +
              v.audio->samples[idx1] * frac;
    } else {
      l = v.audio->samples[idx * ch] * (1 - frac) +
          v.audio->samples[idx1 * ch] * frac;
      r = v.audio->samples[idx * ch + 1] * (1 - frac) +
          v.audio->samples[idx1 * ch + 1] * frac;
    }
    out[i * 2] += l * gl;
    out[i * 2 + 1] += r * gr;
    v.pos += step;
  }
}

inline void stream_cb(float *buffer, int num_frames, int num_channels) {
  Engine &e = engine();
  std::fill(buffer, buffer + num_frames * num_channels, 0.f);
  std::lock_guard<std::mutex> lock(e.mutex);
  const int rate = e.device_rate;
  for (auto &[id, v] : e.sounds)
    mix_voice(v, buffer, num_frames, rate);
  for (auto &[id, v] : e.music)
    mix_voice(v, buffer, num_frames, rate);
  for (auto &[id, st] : e.streams) {
    if (!st.playing || st.paused || !st.callback)
      continue;
    // Invoke the fill callback in buffer_frames chunks, raylib-style,
    // resampling nearest-neighbour when rates differ.
    std::vector<float> tmp(static_cast<size_t>(num_frames) * st.channels);
    st.callback(tmp.data(), static_cast<unsigned int>(num_frames));
    const float gl = std::cos(st.pan * PI * 0.5f) * st.volume;
    const float gr = std::sin(st.pan * PI * 0.5f) * st.volume;
    const double step = static_cast<double>(st.sample_rate) / rate * st.pitch;
    for (int i = 0; i < num_frames; i++) {
      const int src = std::min(num_frames - 1,
                               static_cast<int>(i * step));
      float l = tmp[src * st.channels];
      float r = st.channels > 1 ? tmp[src * st.channels + 1] : l;
      buffer[i * 2] += l * gl;
      buffer[i * 2 + 1] += r * gr;
    }
  }
  if (e.mixed_processor)
    e.mixed_processor(buffer, static_cast<unsigned int>(num_frames));
  const float master = e.master_volume;
  for (int i = 0; i < num_frames * num_channels; i++)
    buffer[i] = std::clamp(buffer[i] * master, -1.f, 1.f);
  // After master and clamping, where a capture can tell a muted game
  // from a sounding one. The mixed processor above still sees the
  // pre-master buffer it always did.
  mixed_capture::recorder().write(buffer, static_cast<std::size_t>(num_frames),
                                  num_channels);
}

inline bool decode_wav(const std::vector<std::uint8_t> &bytes,
                       DecodedAudio &out) {
  if (bytes.size() < 44 ||
      std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
      std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
    return false;
  const auto u32 = [&](size_t off) {
    return static_cast<std::uint32_t>(bytes[off]) |
           (static_cast<std::uint32_t>(bytes[off + 1]) << 8) |
           (static_cast<std::uint32_t>(bytes[off + 2]) << 16) |
           (static_cast<std::uint32_t>(bytes[off + 3]) << 24);
  };
  const auto u16 = [&](size_t off) {
    return static_cast<int>(bytes[off] | (bytes[off + 1] << 8));
  };
  int format = 1, channels = 0, rate = 0, bits = 0;
  size_t data_off = 0, data_size = 0;
  for (size_t off = 12; off + 8 <= bytes.size();) {
    const std::uint32_t chunk = u32(off + 4);
    if (std::memcmp(bytes.data() + off, "fmt ", 4) == 0 && chunk >= 16) {
      format = u16(off + 8);
      channels = u16(off + 10);
      rate = static_cast<int>(u32(off + 12));
      bits = u16(off + 22);
      if (format == 0xfffe && chunk >= 40)
        format = u16(off + 8 + 24); // extensible subformat tag
    } else if (std::memcmp(bytes.data() + off, "data", 4) == 0) {
      data_off = off + 8;
      data_size = std::min<size_t>(chunk, bytes.size() - data_off);
    }
    off += 8 + chunk + (chunk & 1);
  }
  if (channels <= 0 || rate <= 0 || data_size == 0)
    return false;
  const int bytes_per = bits / 8;
  if (bytes_per <= 0)
    return false;
  const size_t frames = data_size / (bytes_per * channels);
  out.samples.resize(frames * channels);
  out.sample_rate = rate;
  out.channels = channels;
  for (size_t i = 0; i < frames * channels; i++) {
    const std::uint8_t *p = bytes.data() + data_off + i * bytes_per;
    float v = 0;
    if (format == 3 && bits == 32) {
      std::memcpy(&v, p, 4);
    } else if (bits == 16) {
      v = static_cast<std::int16_t>(p[0] | (p[1] << 8)) / 32768.f;
    } else if (bits == 8) {
      v = (p[0] - 128) / 128.f;
    } else if (bits == 24) {
      std::int32_t s = p[0] | (p[1] << 8) | (p[2] << 16);
      if (s & 0x800000)
        s |= ~0xffffff;
      v = s / 8388608.f;
    } else if (bits == 32) {
      std::int32_t s;
      std::memcpy(&s, p, 4);
      v = s / 2147483648.f;
    } else {
      return false;
    }
    out.samples[i] = v;
  }
  return true;
}

inline bool decode_audio(const std::vector<std::uint8_t> &bytes,
                         DecodedAudio &out) {
  if (bytes.size() >= 4 && std::memcmp(bytes.data(), "OggS", 4) == 0) {
    int channels = 0, rate = 0;
    short *decoded = nullptr;
    const int samples = stb_vorbis_decode_memory(
        bytes.data(), static_cast<int>(bytes.size()), &channels, &rate,
        &decoded);
    if (samples <= 0 || !decoded)
      return false;
    out.samples.resize(static_cast<size_t>(samples) * channels);
    for (size_t i = 0; i < out.samples.size(); i++)
      out.samples[i] = decoded[i] / 32768.f;
    out.sample_rate = rate;
    out.channels = channels;
    std::free(decoded);
    return true;
  }
  if (bytes.size() >= 3 &&
      (std::memcmp(bytes.data(), "ID3", 3) == 0 ||
       (bytes[0] == 0xff && (bytes[1] & 0xe0) == 0xe0))) {
    drmp3 mp3;
    if (!drmp3_init_memory(&mp3, bytes.data(), bytes.size(), nullptr))
      return false;
    const std::uint64_t frames = drmp3_get_pcm_frame_count(&mp3);
    out.samples.resize(static_cast<size_t>(frames) * mp3.channels);
    const std::uint64_t read = drmp3_read_pcm_frames_f32(
        &mp3, frames, out.samples.data());
    out.samples.resize(static_cast<size_t>(read) * mp3.channels);
    out.sample_rate = static_cast<int>(mp3.sampleRate);
    out.channels = static_cast<int>(mp3.channels);
    drmp3_uninit(&mp3);
    return read > 0;
  }
  return decode_wav(bytes, out);
}

inline std::vector<std::uint8_t> read_file_bytes(const char *path) {
  std::vector<std::uint8_t> bytes;
  if (!path)
    return bytes;
  std::FILE *f = std::fopen(path, "rb");
  if (!f)
    return bytes;
  std::fseek(f, 0, SEEK_END);
  const long size = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  if (size > 0) {
    bytes.resize(static_cast<size_t>(size));
    if (std::fread(bytes.data(), 1, bytes.size(), f) != bytes.size())
      bytes.clear();
  }
  std::fclose(f);
  return bytes;
}

inline SoundType register_sound(std::shared_ptr<DecodedAudio> audio) {
  Engine &e = engine();
  std::lock_guard<std::mutex> lock(e.mutex);
  const std::uint32_t id = e.next_id++;
  Voice v;
  v.audio = std::move(audio);
  e.sounds[id] = std::move(v);
  return SoundType{id};
}

inline Voice *find_sound(std::uint32_t id) {
  auto it = engine().sounds.find(id);
  return it == engine().sounds.end() ? nullptr : &it->second;
}
inline Voice *find_music(std::uint32_t id) {
  auto it = engine().music.find(id);
  return it == engine().music.end() ? nullptr : &it->second;
}

} // namespace audio_detail

inline void InitAudioDevice() {
  audio_detail::Engine &e = audio_detail::engine();
  if (e.device_ready)
    return;
  saudio_desc desc{};
  desc.sample_rate = 44100;
  desc.num_channels = 2;
  desc.buffer_frames = 2048;
  desc.stream_cb = &audio_detail::stream_cb;
  saudio_setup(&desc);
  e.device_ready = saudio_isvalid();
  if (e.device_ready)
    e.device_rate = saudio_sample_rate();
  if (!e.device_ready)
    log_warn("audio requested but no audio device could be opened");
}
inline void CloseAudioDevice() {
  audio_detail::Engine &e = audio_detail::engine();
  if (!e.device_ready)
    return;
  saudio_shutdown();
  e.device_ready = false;
}
inline bool IsAudioDeviceReady() { return audio_detail::engine().device_ready; }
inline void SetMasterVolume(float volume) {
  audio_detail::engine().master_volume = std::clamp(volume, 0.f, 1.f);
}
inline float GetMasterVolume() { return audio_detail::engine().master_volume; }
inline void SetAudioStreamBufferSizeDefault(int size) {
  if (size > 0)
    audio_detail::engine().buffer_frames = size;
}
inline void AttachAudioMixedProcessor(AudioProcessor processor) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().mixed_processor = processor;
}
inline void DetachAudioMixedProcessor(AudioProcessor) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().mixed_processor = nullptr;
}

inline SoundType LoadSound(const char *filename) {
  auto audio = std::make_shared<audio_detail::DecodedAudio>();
  if (!audio_detail::decode_audio(audio_detail::read_file_bytes(filename),
                                  *audio)) {
    log_error("LoadSound: could not decode '{}'", filename ? filename : "");
    return SoundType{};
  }
  return audio_detail::register_sound(std::move(audio));
}
inline SoundType LoadSoundFromWave(WaveType wave) {
  auto audio = std::make_shared<audio_detail::DecodedAudio>();
  audio->samples = wave.samples;
  audio->sample_rate = static_cast<int>(wave.sampleRate);
  audio->channels = static_cast<int>(wave.channels);
  return audio_detail::register_sound(std::move(audio));
}
inline SoundType LoadSoundAlias(SoundType source) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::Voice *src = audio_detail::find_sound(source.id);
  if (!src || !src->audio)
    return SoundType{};
  const std::uint32_t id = audio_detail::engine().next_id++;
  audio_detail::Voice v;
  v.audio = src->audio;
  audio_detail::engine().sounds[id] = std::move(v);
  return SoundType{id};
}
inline void UnloadSoundAlias(SoundType alias) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().sounds.erase(alias.id);
}
inline void UnloadSound(SoundType sound) { UnloadSoundAlias(sound); }
inline void PlaySound(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id)) {
    v->pos = 0;
    v->playing = true;
    v->paused = false;
  }
}
inline void StopSound(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id)) {
    v->playing = false;
    v->pos = 0;
  }
}
inline void PauseSound(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->paused = true;
}
inline void ResumeSound(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->paused = false;
}
inline bool IsSoundPlaying(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_sound(sound.id);
  return v && v->playing && !v->paused;
}
inline void SetSoundVolume(SoundType sound, float volume) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->volume = std::clamp(volume, 0.f, 1.f);
}
inline void SetSoundPitch(SoundType sound, float pitch) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->pitch = std::max(0.01f, pitch);
}
inline void SetSoundPan(SoundType sound, float pan) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->pan = std::clamp(pan, 0.f, 1.f);
}
// The mixer's own playhead, not bookkeeping: Voice::pos is where the
// next callback will read, so pause freezes it for free and a sound
// nobody has mixed yet honestly reads zero.
inline float GetSoundTimeLength(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_sound(sound.id);
  if (!v || !v->audio || v->audio->sample_rate <= 0 || v->audio->channels <= 0)
    return 0.f;
  return static_cast<float>(v->audio->samples.size() / v->audio->channels) /
         static_cast<float>(v->audio->sample_rate);
}
inline float GetSoundTimePlayed(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_sound(sound.id);
  if (!v || !v->audio || v->audio->sample_rate <= 0 || v->audio->channels <= 0)
    return 0.f;
  const double total =
      static_cast<double>(v->audio->samples.size() / v->audio->channels);
  return static_cast<float>(std::min(v->pos, total) / v->audio->sample_rate);
}

bool export_wav(const char *path, std::span<const float> samples,
                int sample_rate, int channels);

inline WaveType LoadWave(const char *filename) {
  WaveType wave{};
  audio_detail::DecodedAudio audio;
  if (!audio_detail::decode_audio(audio_detail::read_file_bytes(filename),
                                  audio))
    return wave;
  wave.channels = static_cast<unsigned int>(audio.channels);
  wave.sampleRate = static_cast<unsigned int>(audio.sample_rate);
  wave.sampleSize = 32;
  wave.frameCount = audio.channels > 0
                        ? static_cast<unsigned int>(audio.samples.size() /
                                                    audio.channels)
                        : 0;
  wave.samples = std::move(audio.samples);
  return wave;
}
inline void UnloadWave(WaveType wave) { (void)wave; }
inline bool ExportWave(WaveType wave, const char *path) {
  return export_wav(path, wave.samples, static_cast<int>(wave.sampleRate),
                    static_cast<int>(wave.channels));
}

inline MusicType LoadMusicStreamFromMemory(const char *,
                                           std::span<const std::uint8_t> data) {
  auto audio = std::make_shared<audio_detail::DecodedAudio>();
  if (!audio_detail::decode_audio(
          std::vector<std::uint8_t>(data.begin(), data.end()), *audio))
    return MusicType{};
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  const std::uint32_t id = audio_detail::engine().next_id++;
  audio_detail::Voice v;
  v.audio = std::move(audio);
  v.loop = true;
  audio_detail::engine().music[id] = std::move(v);
  return MusicType{id, true};
}
inline MusicType LoadMusicStream(const char *filename) {
  auto audio = std::make_shared<audio_detail::DecodedAudio>();
  if (!audio_detail::decode_audio(audio_detail::read_file_bytes(filename),
                                  *audio)) {
    log_error("LoadMusicStream: could not decode '{}'",
              filename ? filename : "");
    return MusicType{};
  }
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  const std::uint32_t id = audio_detail::engine().next_id++;
  audio_detail::Voice v;
  v.audio = std::move(audio);
  v.loop = true;
  audio_detail::engine().music[id] = std::move(v);
  return MusicType{id, true};
}
inline void UnloadMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().music.erase(music.id);
}
inline void PlayMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id)) {
    v->loop = music.looping;
    v->playing = true;
    v->paused = false;
  }
}
inline void StopMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id)) {
    v->playing = false;
    v->pos = 0;
  }
}
inline void PauseMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->paused = true;
}
inline void ResumeMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->paused = false;
}
inline bool IsMusicStreamPlaying(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_music(music.id);
  return v && v->playing && !v->paused;
}
inline void UpdateMusicStream(MusicType) {}
inline void SetMusicVolume(MusicType music, float volume) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->volume = std::clamp(volume, 0.f, 1.f);
}
inline void SetMusicPitch(MusicType music, float pitch) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->pitch = std::max(0.01f, pitch);
}
inline void SetMusicPan(MusicType music, float pan) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->pan = std::clamp(pan, 0.f, 1.f);
}
inline float GetMusicTimePlayed(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_music(music.id);
  if (!v || !v->audio || v->audio->sample_rate <= 0)
    return 0.f;
  return static_cast<float>(v->pos / v->audio->sample_rate);
}
inline float GetMusicTimeLength(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_music(music.id);
  if (!v || !v->audio || v->audio->sample_rate <= 0 || v->audio->channels <= 0)
    return 0.f;
  return static_cast<float>(v->audio->samples.size() / v->audio->channels) /
         static_cast<float>(v->audio->sample_rate);
}
inline void SeekMusicStream(MusicType music, float position) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id); v && v->audio)
    v->pos = std::max(0.f, position) * v->audio->sample_rate;
}

inline AudioStreamType LoadAudioStream(unsigned int sample_rate,
                                       unsigned int sample_size,
                                       unsigned int channels) {
  (void)sample_size;
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  const std::uint32_t id = audio_detail::engine().next_id++;
  audio_detail::StreamState st;
  st.sample_rate = static_cast<int>(sample_rate);
  st.channels = static_cast<int>(channels);
  audio_detail::engine().streams[id] = st;
  return AudioStreamType{id};
}
inline bool IsAudioStreamValid(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  return audio_detail::engine().streams.contains(stream.id);
}
inline void UnloadAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().streams.erase(stream.id);
}
inline void PlayAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end()) {
    it->second.playing = true;
    it->second.paused = false;
  }
}
inline void PauseAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.paused = true;
}
inline void ResumeAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.paused = false;
}
inline void StopAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.playing = false;
}
inline bool IsAudioStreamPlaying(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  return it != audio_detail::engine().streams.end() && it->second.playing &&
         !it->second.paused;
}
inline void SetAudioStreamCallback(AudioStreamType stream,
                                   StreamFillCallback callback) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.callback = callback;
}
inline void SetAudioStreamVolume(AudioStreamType stream, float volume) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.volume = std::clamp(volume, 0.f, 1.f);
}
inline void SetAudioStreamPitch(AudioStreamType stream, float pitch) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.pitch = std::max(0.01f, pitch);
}
inline void SetAudioStreamPan(AudioStreamType stream, float pan) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.pan = std::clamp(pan, 0.f, 1.f);
}

// RAII raw stream (sokol mixer counterpart of the raylib AudioStream).
class AudioStream {
 public:
  AudioStream() = default;
  AudioStream(int sample_rate, int channels, StreamFillCallback fill) {
    open(sample_rate, channels, fill);
  }
  ~AudioStream() { close(); }
  AudioStream(const AudioStream &) = delete;
  AudioStream &operator=(const AudioStream &) = delete;
  AudioStream(AudioStream &&other) noexcept : stream_(other.stream_) {
    other.stream_ = AudioStreamType{};
  }
  AudioStream &operator=(AudioStream &&other) noexcept {
    if (this != &other) {
      close();
      stream_ = other.stream_;
      other.stream_ = AudioStreamType{};
    }
    return *this;
  }

  bool open(int sample_rate, int channels, StreamFillCallback fill) {
    close();
    if (sample_rate <= 0 || channels <= 0 || fill == nullptr)
      return false;
    stream_ = LoadAudioStream(static_cast<unsigned int>(sample_rate), 32,
                              static_cast<unsigned int>(channels));
    if (!IsAudioStreamValid(stream_)) {
      stream_ = AudioStreamType{};
      return false;
    }
    rate_ = sample_rate;
    channels_ = channels;
    SetAudioStreamCallback(stream_, fill);
    return true;
  }
  void close() {
    if (!valid())
      return;
    StopAudioStream(stream_);
    UnloadAudioStream(stream_);
    stream_ = AudioStreamType{};
  }
  [[nodiscard]] bool valid() const { return IsAudioStreamValid(stream_); }
  void start() { PlayAudioStream(stream_); }
  void pause() { PauseAudioStream(stream_); }
  void resume() { ResumeAudioStream(stream_); }
  void stop() { StopAudioStream(stream_); }
  [[nodiscard]] bool is_playing() const {
    return IsAudioStreamPlaying(stream_);
  }
  [[nodiscard]] int sample_rate() const { return rate_; }
  [[nodiscard]] int channels() const { return channels_; }
  [[nodiscard]] AudioStreamType native() const { return stream_; }

 private:
  AudioStreamType stream_{};
  int rate_ = 0;
  int channels_ = 0;
};
#else
struct SoundStub {};
struct MusicStub {
  bool looping = false;
};
struct WaveStub {
  unsigned int frameCount = 0;
  unsigned int sampleRate = 0;
  unsigned int sampleSize = 0;
  unsigned int channels = 0;
  void *data = nullptr;
};
using SoundType = SoundStub;
using MusicType = MusicStub;
using WaveType = WaveStub;
using AudioStreamType = struct AudioStreamHandle {
  std::uint32_t id = 0;
};
using StreamFillCallback = void (*)(void *buffer, unsigned int frames);
using AudioProcessor = void (*)(void *buffer, unsigned int frames);

inline void InitAudioDevice() {
  warn_once(0, "@notimplemented InitAudioDevice on this backend");
}
inline void CloseAudioDevice() {}
inline bool IsAudioDeviceReady() { return false; }
inline void SetMasterVolume(float) {}
inline float GetMasterVolume() { return 1.f; }
inline void SetAudioStreamBufferSizeDefault(int) {}
inline void AttachAudioMixedProcessor(AudioProcessor) {}
inline void DetachAudioMixedProcessor(AudioProcessor) {}
inline SoundType LoadSound(const char *) { return {}; }
inline SoundType LoadSoundFromWave(WaveType) { return {}; }
inline SoundType LoadSoundAlias(SoundType) { return {}; }
inline void UnloadSoundAlias(SoundType) {}
inline void UnloadSound(SoundType) {}
inline void PlaySound(SoundType) {}
inline void StopSound(SoundType) {}
inline void PauseSound(SoundType) {}
inline void ResumeSound(SoundType) {}
inline bool IsSoundPlaying(SoundType) { return false; }
inline void SetSoundVolume(SoundType, float) {}
inline void SetSoundPitch(SoundType, float) {}
inline void SetSoundPan(SoundType, float) {}
// No device, no decoded sound, no playhead: zero rather than a guess.
inline float GetSoundTimePlayed(SoundType) { return 0.f; }
inline float GetSoundTimeLength(SoundType) { return 0.f; }
inline WaveType LoadWave(const char *) { return {}; }
inline void UnloadWave(WaveType) {}
inline bool ExportWave(WaveType, const char *) { return false; }
inline MusicType LoadMusicStream(const char *) { return {}; }
inline MusicType LoadMusicStreamFromMemory(const char *,
                                           std::span<const std::uint8_t>) {
  return {};
}
inline void UnloadMusicStream(MusicType) {}
inline void PlayMusicStream(MusicType) {}
inline void StopMusicStream(MusicType) {}
inline void PauseMusicStream(MusicType) {}
inline void ResumeMusicStream(MusicType) {}
inline bool IsMusicStreamPlaying(MusicType) { return false; }
inline void UpdateMusicStream(MusicType) {}
inline void SetMusicVolume(MusicType, float) {}
inline void SetMusicPitch(MusicType, float) {}
inline void SetMusicPan(MusicType, float) {}
inline float GetMusicTimePlayed(MusicType) { return 0.f; }
inline float GetMusicTimeLength(MusicType) { return 0.f; }
inline void SeekMusicStream(MusicType, float) {}
inline AudioStreamType LoadAudioStream(unsigned int, unsigned int,
                                       unsigned int) {
  return {};
}
inline bool IsAudioStreamValid(AudioStreamType) { return false; }
inline void UnloadAudioStream(AudioStreamType) {}
inline void PlayAudioStream(AudioStreamType) {}
inline void PauseAudioStream(AudioStreamType) {}
inline void ResumeAudioStream(AudioStreamType) {}
inline void StopAudioStream(AudioStreamType) {}
inline bool IsAudioStreamPlaying(AudioStreamType) { return false; }
inline void SetAudioStreamCallback(AudioStreamType, StreamFillCallback) {}
inline void SetAudioStreamVolume(AudioStreamType, float) {}
inline void SetAudioStreamPitch(AudioStreamType, float) {}
inline void SetAudioStreamPan(AudioStreamType, float) {}

class AudioStream {
 public:
  AudioStream() = default;
  AudioStream(int, int, StreamFillCallback) {}
  bool open(int, int, StreamFillCallback) { return false; }
  void close() {}
  [[nodiscard]] bool valid() const { return false; }
  void start() {}
  void pause() {}
  void resume() {}
  void stop() {}
  [[nodiscard]] bool is_playing() const { return false; }
  [[nodiscard]] int sample_rate() const { return 0; }
  [[nodiscard]] int channels() const { return 0; }
  [[nodiscard]] AudioStreamType native() const { return {}; }
};
#endif

inline SoundType load_sound_from_samples(std::span<const float> samples,
                                         int sample_rate, int channels = 1) {
  if (samples.empty() || sample_rate <= 0 || channels <= 0) return SoundType{};
#ifdef AFTER_HOURS_USE_RAYLIB
  const auto frames =
      static_cast<unsigned int>(samples.size() / static_cast<size_t>(channels));
  if (frames == 0) return SoundType{};
  float *copy = static_cast<float *>(
      std::malloc(samples.size() * sizeof(float)));
  if (!copy) return SoundType{};
  std::memcpy(copy, samples.data(), samples.size() * sizeof(float));
  WaveType wave{.frameCount = frames,
                .sampleRate = static_cast<unsigned int>(sample_rate),
                .sampleSize = 32,
                .channels = static_cast<unsigned int>(channels),
                .data = copy};
  SoundType sound = raylib::LoadSoundFromWave(wave);
  std::free(copy);
  return sound;
#elif defined(AFTER_HOURS_SOKOL)
  auto audio = std::make_shared<audio_detail::DecodedAudio>();
  audio->samples.assign(samples.begin(), samples.end());
  audio->sample_rate = sample_rate;
  audio->channels = channels;
  return audio_detail::register_sound(std::move(audio));
#else
  warn_once(0, "@notimplemented load_sound_from_samples on this backend");
  return SoundType{};
#endif
}

// 16-bit PCM WAV via plain file I/O, so it works on every backend.
inline bool export_wav(const char *path, std::span<const float> samples,
                       int sample_rate, int channels = 1) {
  if (!path || samples.empty() || sample_rate <= 0 || channels <= 0)
    return false;
  std::FILE *f = std::fopen(path, "wb");
  if (!f) return false;
  const auto data_bytes =
      static_cast<std::uint32_t>(samples.size() * sizeof(std::int16_t));
  const auto write_u32 = [&](std::uint32_t v) {
    const unsigned char b[4] = {static_cast<unsigned char>(v & 0xff),
                                static_cast<unsigned char>((v >> 8) & 0xff),
                                static_cast<unsigned char>((v >> 16) & 0xff),
                                static_cast<unsigned char>((v >> 24) & 0xff)};
    std::fwrite(b, 1, 4, f);
  };
  const auto write_u16 = [&](std::uint16_t v) {
    const unsigned char b[2] = {static_cast<unsigned char>(v & 0xff),
                                static_cast<unsigned char>((v >> 8) & 0xff)};
    std::fwrite(b, 1, 2, f);
  };
  std::fwrite("RIFF", 1, 4, f);
  write_u32(36 + data_bytes);
  std::fwrite("WAVEfmt ", 1, 8, f);
  write_u32(16);
  write_u16(1); // PCM
  write_u16(static_cast<std::uint16_t>(channels));
  write_u32(static_cast<std::uint32_t>(sample_rate));
  write_u32(static_cast<std::uint32_t>(sample_rate * channels * 2));
  write_u16(static_cast<std::uint16_t>(channels * 2));
  write_u16(16);
  std::fwrite("data", 1, 4, f);
  write_u32(data_bytes);
  for (float s : samples) {
    const float clamped = std::clamp(s, -1.f, 1.f);
    auto v = static_cast<std::int16_t>(clamped * 32767.f);
    write_u16(static_cast<std::uint16_t>(v));
  }
  return std::fclose(f) == 0;
}

// Capture what the mixer produced (see mixed_audio_capture.h). Sokol
// captures post-master in its stream callback, so driving that callback
// by hand captures headless, with no device. Raylib captures through a
// mixed processor, which needs a live device and is the last buffer
// raylib shows anyone; its device rate is not queryable through raylib,
// so a raylib capture records 44100 unless the caller says otherwise.
// The stub has no mixer and returns false rather than capturing zeros.
inline bool start_mixed_capture(std::size_t capacity_frames,
                                int sample_rate = 0) {
#ifdef AFTER_HOURS_USE_RAYLIB
  static bool attached = false;
  mixed_capture::recorder().start(capacity_frames,
                                  sample_rate > 0 ? sample_rate : 44100, 2);
  if (!attached) {
    AttachAudioMixedProcessor([](void *buffer, unsigned int frames) {
      mixed_capture::recorder().write(static_cast<const float *>(buffer),
                                      frames, 2);
    });
    attached = true;
  }
  return mixed_capture::recorder().active();
#elif defined(AFTER_HOURS_SOKOL)
  mixed_capture::recorder().start(
      capacity_frames,
      sample_rate > 0 ? sample_rate : audio_detail::engine().device_rate, 2);
  return mixed_capture::recorder().active();
#else
  (void)capacity_frames;
  (void)sample_rate;
  return false;
#endif
}

// Stopping keeps the capture; the raylib processor stays attached and
// writes to an inactive recorder, because detaching from whichever
// thread stops a test is a worse trade than a branch per callback.
inline mixed_capture::Stats stop_mixed_capture() {
  mixed_capture::recorder().stop();
  return mixed_capture::recorder().stats();
}

inline bool export_mixed_capture_wav(const char *path) {
  const auto stats = mixed_capture::recorder().stats();
  return export_wav(path, mixed_capture::recorder().samples(),
                    stats.sample_rate, stats.channels);
}

namespace synth {

// Synthesized beep: a sine at freq Hz for seconds, with a short attack and
// release envelope so it clicks less. Returns a SoundType the caller owns
// (UnloadSound when done); the audio device must already be initialised.
// Non-positive inputs return an empty sound without touching audio.
inline SoundType beep(float freq, float seconds) {
#ifdef AFTER_HOURS_USE_RAYLIB
  if (!(freq > 0.f) || !(seconds > 0.f))
    return SoundType{};
  constexpr int sample_rate = 44100;
  const int frames = static_cast<int>(sample_rate * seconds);
  std::vector<short> samples(static_cast<size_t>(frames));
  const int attack = sample_rate / 200;
  const int release = sample_rate / 80;
  for (int i = 0; i < frames; i++) {
    const float t = static_cast<float>(i) / static_cast<float>(sample_rate);
    const float env =
        std::min(1.f, static_cast<float>(i) / static_cast<float>(attack)) *
        std::min(1.f, static_cast<float>(frames - i) /
                           static_cast<float>(release));
    samples[static_cast<size_t>(i)] = static_cast<short>(
        sinf(2.f * PI * freq * t) * env * 8000.f);
  }
  WaveType wave{.frameCount = static_cast<unsigned>(frames),
                .sampleRate = static_cast<unsigned>(sample_rate),
                .sampleSize = 16,
                .channels = 1,
                .data = samples.data()};
  return ::afterhours::LoadSoundFromWave(wave);
#elif defined(AFTER_HOURS_SOKOL)
  if (!(freq > 0.f) || !(seconds > 0.f))
    return SoundType{};
  constexpr int sample_rate = 44100;
  const int frames = static_cast<int>(sample_rate * seconds);
  std::vector<float> samples(static_cast<size_t>(frames));
  const int attack = sample_rate / 200;
  const int release = sample_rate / 80;
  for (int i = 0; i < frames; i++) {
    const float t = static_cast<float>(i) / static_cast<float>(sample_rate);
    const float env =
        std::min(1.f, static_cast<float>(i) / static_cast<float>(attack)) *
        std::min(1.f, static_cast<float>(frames - i) /
                          static_cast<float>(release));
    samples[static_cast<size_t>(i)] =
        sinf(2.f * PI * freq * t) * env * 0.25f;
  }
  return load_sound_from_samples(samples, sample_rate, 1);
#else
  (void)freq;
  (void)seconds;
  log_error("@notimplemented synth::beep");
  return SoundType{};
#endif
}

} // namespace synth

} // namespace afterhours

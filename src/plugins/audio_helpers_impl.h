#pragma once

// The audio bodies: raylib forwards, the sokol mixer and its decoders,
// sample loading, WAV export and the synthesized beep. Included by
// audio_helpers.h in header-only mode, and by src/lib/audio_helpers.cpp
// in compiled mode. The bodies are the ones that were in the header, in
// the same order, so the mixer still inlines its own voice loop at -O2.
//
// The decoders are declarations here and nowhere else in this library:
// sokol_audio, stb_vorbis and dr_mp3 are implemented by the one
// SOKOL_IMPL translation unit a sokol game already has (see
// examples/web/sokol_impl.cc), exactly as they were when these bodies
// were in the header. Nothing here defines an implementation macro.

#include "audio_helpers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

#ifdef AFTER_HOURS_SOKOL
#include <sokol/sokol_audio.h>
#include <stb/dr_mp3.h>
#define STB_VORBIS_HEADER_ONLY
#include <stb/stb_vorbis.h>
#undef STB_VORBIS_HEADER_ONLY
#endif
#include "../logging.h"

#ifdef AFTER_HOURS_USE_RAYLIB

namespace afterhours {

AH_DEF void InitAudioDevice() { raylib::InitAudioDevice(); }

AH_DEF void CloseAudioDevice() { raylib::CloseAudioDevice(); }

AH_DEF bool IsAudioDeviceReady() { return raylib::IsAudioDeviceReady(); }

AH_DEF void SetMasterVolume(float volume) { raylib::SetMasterVolume(volume); }

AH_DEF float GetMasterVolume() { return raylib::GetMasterVolume(); }

AH_DEF void SetAudioStreamBufferSizeDefault(int size) {
  raylib::SetAudioStreamBufferSizeDefault(size);
}

AH_DEF void PlaySound(raylib::Sound sound) { raylib::PlaySound(sound); }

AH_DEF void StopSound(raylib::Sound sound) { raylib::StopSound(sound); }

AH_DEF void PauseSound(raylib::Sound sound) { raylib::PauseSound(sound); }

AH_DEF void ResumeSound(raylib::Sound sound) { raylib::ResumeSound(sound); }

AH_DEF void SetSoundPitch(raylib::Sound sound, float pitch) {
  raylib::SetSoundPitch(sound, pitch);
}

AH_DEF void SetSoundPan(raylib::Sound sound, float pan) {
  raylib::SetSoundPan(sound, pan);
}

AH_DEF bool IsSoundPlaying(raylib::Sound sound) {
  return raylib::IsSoundPlaying(sound);
}

AH_DEF void SetSoundVolume(raylib::Sound sound, float volume) {
  raylib::SetSoundVolume(sound, volume);
}

AH_DEF void UnloadSound(raylib::Sound sound) { raylib::UnloadSound(sound); }

AH_DEF raylib::Sound LoadSound(const char *filename) {
  return raylib::LoadSound(filename);
}

AH_DEF raylib::Sound LoadSoundFromWave(raylib::Wave wave) {
  return raylib::LoadSoundFromWave(wave);
}

AH_DEF SoundType LoadSoundAlias(SoundType source) {
  return raylib::LoadSoundAlias(source);
}

AH_DEF void UnloadSoundAlias(SoundType alias) {
  raylib::UnloadSoundAlias(alias);
}

AH_DEF raylib::Wave LoadWave(const char *filename) {
  return raylib::LoadWave(filename);
}

AH_DEF void UnloadWave(raylib::Wave wave) { raylib::UnloadWave(wave); }

AH_DEF bool ExportWave(raylib::Wave wave, const char *path) {
  return raylib::ExportWave(wave, path);
}

AH_DEF void PlayMusicStream(raylib::Music music) {
  raylib::PlayMusicStream(music);
}

AH_DEF void StopMusicStream(raylib::Music music) {
  raylib::StopMusicStream(music);
}

AH_DEF bool IsMusicStreamPlaying(raylib::Music music) {
  return raylib::IsMusicStreamPlaying(music);
}

AH_DEF void UpdateMusicStream(raylib::Music music) {
  raylib::UpdateMusicStream(music);
}

AH_DEF void SetMusicVolume(raylib::Music music, float volume) {
  raylib::SetMusicVolume(music, volume);
}

AH_DEF void PauseMusicStream(raylib::Music music) {
  raylib::PauseMusicStream(music);
}

AH_DEF void ResumeMusicStream(raylib::Music music) {
  raylib::ResumeMusicStream(music);
}

AH_DEF void SetMusicPitch(raylib::Music music, float pitch) {
  raylib::SetMusicPitch(music, pitch);
}

AH_DEF void SetMusicPan(raylib::Music music, float pan) {
  raylib::SetMusicPan(music, pan);
}

AH_DEF float GetMusicTimePlayed(raylib::Music music) {
  return raylib::GetMusicTimePlayed(music);
}

AH_DEF float GetMusicTimeLength(raylib::Music music) {
  return raylib::GetMusicTimeLength(music);
}

AH_DEF void SeekMusicStream(raylib::Music music, float position) {
  raylib::SeekMusicStream(music, position);
}

AH_DEF void UnloadMusicStream(raylib::Music music) {
  raylib::UnloadMusicStream(music);
}

AH_DEF raylib::Music LoadMusicStream(const char *filename) {
  return raylib::LoadMusicStream(filename);
}

AH_DEF raylib::Music LoadMusicStreamFromMemory(
    const char *fileType, std::span<const std::uint8_t> data) {
  return raylib::LoadMusicStreamFromMemory(
      fileType, data.data(), static_cast<int>(data.size()));
}

AH_DEF AudioStreamType LoadAudioStream(unsigned int sample_rate,
                                       unsigned int sample_size,
                                       unsigned int channels) {
  return raylib::LoadAudioStream(sample_rate, sample_size, channels);
}

AH_DEF bool IsAudioStreamValid(AudioStreamType stream) {
  return raylib::IsAudioStreamValid(stream);
}

AH_DEF void UnloadAudioStream(AudioStreamType stream) {
  raylib::UnloadAudioStream(stream);
}

AH_DEF void PlayAudioStream(AudioStreamType stream) {
  raylib::PlayAudioStream(stream);
}

AH_DEF void PauseAudioStream(AudioStreamType stream) {
  raylib::PauseAudioStream(stream);
}

AH_DEF void ResumeAudioStream(AudioStreamType stream) {
  raylib::ResumeAudioStream(stream);
}

AH_DEF void StopAudioStream(AudioStreamType stream) {
  raylib::StopAudioStream(stream);
}

AH_DEF bool IsAudioStreamPlaying(AudioStreamType stream) {
  return raylib::IsAudioStreamPlaying(stream);
}

AH_DEF void SetAudioStreamCallback(AudioStreamType stream,
                                   StreamFillCallback callback) {
  raylib::SetAudioStreamCallback(stream, callback);
}

AH_DEF void SetAudioStreamVolume(AudioStreamType stream, float volume) {
  raylib::SetAudioStreamVolume(stream, volume);
}

AH_DEF void SetAudioStreamPitch(AudioStreamType stream, float pitch) {
  raylib::SetAudioStreamPitch(stream, pitch);
}

AH_DEF void SetAudioStreamPan(AudioStreamType stream, float pan) {
  raylib::SetAudioStreamPan(stream, pan);
}

AH_DEF void AttachAudioMixedProcessor(AudioProcessor processor) {
  raylib::AttachAudioMixedProcessor(processor);
}

AH_DEF void DetachAudioMixedProcessor(AudioProcessor processor) {
  raylib::DetachAudioMixedProcessor(processor);
}

AH_DEF AudioStream::AudioStream(int sample_rate, int channels, StreamFillCallback fill) {
  open(sample_rate, channels, fill);
}

AH_DEF AudioStream::~AudioStream() { close(); }

AH_DEF AudioStream::AudioStream(AudioStream &&other) noexcept : stream_(other.stream_) {
  other.stream_ = AudioStreamType{};
}

AH_DEF AudioStream &AudioStream::operator=(AudioStream &&other) noexcept {
  if (this != &other) {
    close();
    stream_ = other.stream_;
    other.stream_ = AudioStreamType{};
  }
  return *this;
}

AH_DEF bool AudioStream::open(int sample_rate, int channels, StreamFillCallback fill) {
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

AH_DEF void AudioStream::close() {
  if (!valid()) return;
  raylib::StopAudioStream(stream_);
  raylib::UnloadAudioStream(stream_);
  stream_ = AudioStreamType{};
}

} // namespace afterhours
#elif defined(AFTER_HOURS_SOKOL)

namespace afterhours::audio_detail {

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

AH_DEF Engine &engine() {
  static Engine e;
  return e;
}

AH_DEF void mix_voice(Voice &v, float *out, int frames, int device_rate) {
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

AH_DEF void stream_cb(float *buffer, int num_frames, int num_channels) {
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
}

AH_DEF bool decode_wav(const std::vector<std::uint8_t> &bytes,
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

AH_DEF bool decode_audio(const std::vector<std::uint8_t> &bytes,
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

AH_DEF std::vector<std::uint8_t> read_file_bytes(const char *path) {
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

AH_DEF SoundType register_sound(std::shared_ptr<DecodedAudio> audio) {
  Engine &e = engine();
  std::lock_guard<std::mutex> lock(e.mutex);
  const std::uint32_t id = e.next_id++;
  Voice v;
  v.audio = std::move(audio);
  e.sounds[id] = std::move(v);
  return SoundType{id};
}

AH_DEF Voice *find_sound(std::uint32_t id) {
  auto it = engine().sounds.find(id);
  return it == engine().sounds.end() ? nullptr : &it->second;
}

AH_DEF Voice *find_music(std::uint32_t id) {
  auto it = engine().music.find(id);
  return it == engine().music.end() ? nullptr : &it->second;
}

} // namespace afterhours::audio_detail

namespace afterhours {

AH_DEF void InitAudioDevice() {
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

AH_DEF void CloseAudioDevice() {
  audio_detail::Engine &e = audio_detail::engine();
  if (!e.device_ready)
    return;
  saudio_shutdown();
  e.device_ready = false;
}

AH_DEF bool IsAudioDeviceReady() { return audio_detail::engine().device_ready; }

AH_DEF void SetMasterVolume(float volume) {
  audio_detail::engine().master_volume = std::clamp(volume, 0.f, 1.f);
}

AH_DEF float GetMasterVolume() { return audio_detail::engine().master_volume; }

AH_DEF void SetAudioStreamBufferSizeDefault(int size) {
  if (size > 0)
    audio_detail::engine().buffer_frames = size;
}

AH_DEF void AttachAudioMixedProcessor(AudioProcessor processor) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().mixed_processor = processor;
}

AH_DEF void DetachAudioMixedProcessor(AudioProcessor) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().mixed_processor = nullptr;
}

AH_DEF SoundType LoadSound(const char *filename) {
  auto audio = std::make_shared<audio_detail::DecodedAudio>();
  if (!audio_detail::decode_audio(audio_detail::read_file_bytes(filename),
                                  *audio)) {
    log_error("LoadSound: could not decode '{}'", filename ? filename : "");
    return SoundType{};
  }
  return audio_detail::register_sound(std::move(audio));
}

AH_DEF SoundType LoadSoundFromWave(WaveType wave) {
  auto audio = std::make_shared<audio_detail::DecodedAudio>();
  audio->samples = wave.samples;
  audio->sample_rate = static_cast<int>(wave.sampleRate);
  audio->channels = static_cast<int>(wave.channels);
  return audio_detail::register_sound(std::move(audio));
}

AH_DEF SoundType LoadSoundAlias(SoundType source) {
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

AH_DEF void UnloadSoundAlias(SoundType alias) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().sounds.erase(alias.id);
}

AH_DEF void UnloadSound(SoundType sound) { UnloadSoundAlias(sound); }

AH_DEF void PlaySound(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id)) {
    v->pos = 0;
    v->playing = true;
    v->paused = false;
  }
}

AH_DEF void StopSound(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id)) {
    v->playing = false;
    v->pos = 0;
  }
}

AH_DEF void PauseSound(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->paused = true;
}

AH_DEF void ResumeSound(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->paused = false;
}

AH_DEF bool IsSoundPlaying(SoundType sound) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_sound(sound.id);
  return v && v->playing && !v->paused;
}

AH_DEF void SetSoundVolume(SoundType sound, float volume) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->volume = std::clamp(volume, 0.f, 1.f);
}

AH_DEF void SetSoundPitch(SoundType sound, float pitch) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->pitch = std::max(0.01f, pitch);
}

AH_DEF void SetSoundPan(SoundType sound, float pan) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_sound(sound.id))
    v->pan = std::clamp(pan, 0.f, 1.f);
}

AH_DEF WaveType LoadWave(const char *filename) {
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

AH_DEF void UnloadWave(WaveType wave) { (void)wave; }

AH_DEF bool ExportWave(WaveType wave, const char *path) {
  return export_wav(path, wave.samples, static_cast<int>(wave.sampleRate),
                    static_cast<int>(wave.channels));
}

AH_DEF MusicType LoadMusicStreamFromMemory(const char *,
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

AH_DEF MusicType LoadMusicStream(const char *filename) {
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

AH_DEF void UnloadMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().music.erase(music.id);
}

AH_DEF void PlayMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id)) {
    v->loop = music.looping;
    v->playing = true;
    v->paused = false;
  }
}

AH_DEF void StopMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id)) {
    v->playing = false;
    v->pos = 0;
  }
}

AH_DEF void PauseMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->paused = true;
}

AH_DEF void ResumeMusicStream(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->paused = false;
}

AH_DEF bool IsMusicStreamPlaying(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_music(music.id);
  return v && v->playing && !v->paused;
}

AH_DEF void UpdateMusicStream(MusicType) {}

AH_DEF void SetMusicVolume(MusicType music, float volume) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->volume = std::clamp(volume, 0.f, 1.f);
}

AH_DEF void SetMusicPitch(MusicType music, float pitch) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->pitch = std::max(0.01f, pitch);
}

AH_DEF void SetMusicPan(MusicType music, float pan) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id))
    v->pan = std::clamp(pan, 0.f, 1.f);
}

AH_DEF float GetMusicTimePlayed(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_music(music.id);
  if (!v || !v->audio || v->audio->sample_rate <= 0)
    return 0.f;
  return static_cast<float>(v->pos / v->audio->sample_rate);
}

AH_DEF float GetMusicTimeLength(MusicType music) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto *v = audio_detail::find_music(music.id);
  if (!v || !v->audio || v->audio->sample_rate <= 0 || v->audio->channels <= 0)
    return 0.f;
  return static_cast<float>(v->audio->samples.size() / v->audio->channels) /
         static_cast<float>(v->audio->sample_rate);
}

AH_DEF void SeekMusicStream(MusicType music, float position) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  if (auto *v = audio_detail::find_music(music.id); v && v->audio)
    v->pos = std::max(0.f, position) * v->audio->sample_rate;
}

AH_DEF AudioStreamType LoadAudioStream(unsigned int sample_rate,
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

AH_DEF bool IsAudioStreamValid(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  return audio_detail::engine().streams.contains(stream.id);
}

AH_DEF void UnloadAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  audio_detail::engine().streams.erase(stream.id);
}

AH_DEF void PlayAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end()) {
    it->second.playing = true;
    it->second.paused = false;
  }
}

AH_DEF void PauseAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.paused = true;
}

AH_DEF void ResumeAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.paused = false;
}

AH_DEF void StopAudioStream(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.playing = false;
}

AH_DEF bool IsAudioStreamPlaying(AudioStreamType stream) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  return it != audio_detail::engine().streams.end() && it->second.playing &&
         !it->second.paused;
}

AH_DEF void SetAudioStreamCallback(AudioStreamType stream,
                                   StreamFillCallback callback) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.callback = callback;
}

AH_DEF void SetAudioStreamVolume(AudioStreamType stream, float volume) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.volume = std::clamp(volume, 0.f, 1.f);
}

AH_DEF void SetAudioStreamPitch(AudioStreamType stream, float pitch) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.pitch = std::max(0.01f, pitch);
}

AH_DEF void SetAudioStreamPan(AudioStreamType stream, float pan) {
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  auto it = audio_detail::engine().streams.find(stream.id);
  if (it != audio_detail::engine().streams.end())
    it->second.pan = std::clamp(pan, 0.f, 1.f);
}

AH_DEF AudioStream::AudioStream(int sample_rate, int channels, StreamFillCallback fill) {
  open(sample_rate, channels, fill);
}

AH_DEF AudioStream::~AudioStream() { close(); }

AH_DEF AudioStream::AudioStream(AudioStream &&other) noexcept : stream_(other.stream_) {
  other.stream_ = AudioStreamType{};
}

AH_DEF AudioStream &AudioStream::operator=(AudioStream &&other) noexcept {
  if (this != &other) {
    close();
    stream_ = other.stream_;
    other.stream_ = AudioStreamType{};
  }
  return *this;
}

AH_DEF bool AudioStream::open(int sample_rate, int channels, StreamFillCallback fill) {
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

AH_DEF void AudioStream::close() {
  if (!valid())
    return;
  StopAudioStream(stream_);
  UnloadAudioStream(stream_);
  stream_ = AudioStreamType{};
}

} // namespace afterhours
#endif

namespace afterhours {

AH_DEF SoundType load_sound_from_samples(std::span<const float> samples,
                                         int sample_rate, int channels) {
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

AH_DEF bool export_wav(const char *path, std::span<const float> samples,
                       int sample_rate, int channels) {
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

} // namespace afterhours

namespace afterhours::synth {

AH_DEF SoundType beep(float freq, float seconds) {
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

} // namespace afterhours::synth

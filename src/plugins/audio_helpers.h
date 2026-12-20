#pragma once

#include "../config.h"

#include <cstdint>
#include <span>
#include <vector>

#include "../developer.h"
#include "../warn_once.h"

// The audio device, sounds, music and callback streams, in the raylib
// spelling every backend answers to. Only the types and declarations
// are here: the raylib forwards, the whole sokol mixer with its WAV,
// OGG and MP3 decoders, and the sample and synth helpers are bodies in
// audio_helpers_impl.h, so a compiled unit never sees sokol_audio,
// dr_mp3 or stb_vorbis. The stub backend is the exception and stays
// inline below, because there is no body to compile and a none game
// should not acquire a link dependency for a no-op. The raw stream's
// field accessors and one-call controls stay inline too.

namespace afterhours {

#ifdef AFTER_HOURS_USE_RAYLIB
using SoundType = raylib::Sound;
using MusicType = raylib::Music;
using WaveType = raylib::Wave;

void InitAudioDevice();
void CloseAudioDevice();
bool IsAudioDeviceReady();
void SetMasterVolume(float volume);
float GetMasterVolume();
void SetAudioStreamBufferSizeDefault(int size);

void PlaySound(raylib::Sound sound);
void StopSound(raylib::Sound sound);
void PauseSound(raylib::Sound sound);
void ResumeSound(raylib::Sound sound);
void SetSoundPitch(raylib::Sound sound, float pitch);
void SetSoundPan(raylib::Sound sound, float pan);
bool IsSoundPlaying(raylib::Sound sound);
void SetSoundVolume(raylib::Sound sound, float volume);
void UnloadSound(raylib::Sound sound);
raylib::Sound LoadSound(const char *filename);
raylib::Sound LoadSoundFromWave(raylib::Wave wave);
SoundType LoadSoundAlias(SoundType source);
void UnloadSoundAlias(SoundType alias);

raylib::Wave LoadWave(const char *filename);
void UnloadWave(raylib::Wave wave);
bool ExportWave(raylib::Wave wave, const char *path);

void PlayMusicStream(raylib::Music music);
void StopMusicStream(raylib::Music music);
bool IsMusicStreamPlaying(raylib::Music music);
void UpdateMusicStream(raylib::Music music);
void SetMusicVolume(raylib::Music music, float volume);

void PauseMusicStream(raylib::Music music);

void ResumeMusicStream(raylib::Music music);

void SetMusicPitch(raylib::Music music, float pitch);

void SetMusicPan(raylib::Music music, float pan);

float GetMusicTimePlayed(raylib::Music music);

float GetMusicTimeLength(raylib::Music music);

void SeekMusicStream(raylib::Music music, float position);

void UnloadMusicStream(raylib::Music music);
raylib::Music LoadMusicStream(const char *filename);
raylib::Music LoadMusicStreamFromMemory(
    const char *fileType, std::span<const std::uint8_t> data);

using AudioStreamType = raylib::AudioStream;
// Fill callback: buffer is interleaved 32-bit float, frames*channels long.
using StreamFillCallback = raylib::AudioCallback;

AudioStreamType LoadAudioStream(unsigned int sample_rate,
                                unsigned int sample_size,
                                unsigned int channels);
bool IsAudioStreamValid(AudioStreamType stream);
void UnloadAudioStream(AudioStreamType stream);
void PlayAudioStream(AudioStreamType stream);
void PauseAudioStream(AudioStreamType stream);
void ResumeAudioStream(AudioStreamType stream);
void StopAudioStream(AudioStreamType stream);
bool IsAudioStreamPlaying(AudioStreamType stream);
void SetAudioStreamCallback(AudioStreamType stream,
                            StreamFillCallback callback);
void SetAudioStreamVolume(AudioStreamType stream, float volume);
void SetAudioStreamPitch(AudioStreamType stream, float pitch);
void SetAudioStreamPan(AudioStreamType stream, float pan);
using AudioProcessor = raylib::AudioCallback;
void AttachAudioMixedProcessor(AudioProcessor processor);
void DetachAudioMixedProcessor(AudioProcessor processor);

// RAII raw stream; format is fixed at creation. No non-raylib version:
// raylib has no userdata for the callback, so it must be a plain function.
class AudioStream {
 public:
  AudioStream() = default;
  AudioStream(int sample_rate, int channels, StreamFillCallback fill);
  ~AudioStream();
  AudioStream(const AudioStream &) = delete;
  AudioStream &operator=(const AudioStream &) = delete;
  AudioStream(AudioStream &&other) noexcept;
  AudioStream &operator=(AudioStream &&other) noexcept;

  bool open(int sample_rate, int channels, StreamFillCallback fill);
  void close();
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

// The sokol mixer callback. The engine behind it (voices, streams, the
// decoders) lives in audio_helpers_impl.h; this one name stays declared
// because sokol_audio is handed it at setup and the audio test drives
// the mixer through it without a device.
void stream_cb(float *buffer, int num_frames, int num_channels);

} // namespace audio_detail

void InitAudioDevice();
void CloseAudioDevice();
bool IsAudioDeviceReady();
void SetMasterVolume(float volume);
float GetMasterVolume();
void SetAudioStreamBufferSizeDefault(int size);
void AttachAudioMixedProcessor(AudioProcessor processor);
void DetachAudioMixedProcessor(AudioProcessor);

SoundType LoadSound(const char *filename);
SoundType LoadSoundFromWave(WaveType wave);
SoundType LoadSoundAlias(SoundType source);
void UnloadSoundAlias(SoundType alias);
void UnloadSound(SoundType sound);
void PlaySound(SoundType sound);
void StopSound(SoundType sound);
void PauseSound(SoundType sound);
void ResumeSound(SoundType sound);
bool IsSoundPlaying(SoundType sound);
void SetSoundVolume(SoundType sound, float volume);
void SetSoundPitch(SoundType sound, float pitch);
void SetSoundPan(SoundType sound, float pan);

WaveType LoadWave(const char *filename);
void UnloadWave(WaveType wave);
bool ExportWave(WaveType wave, const char *path);

MusicType LoadMusicStreamFromMemory(const char *,
                                    std::span<const std::uint8_t> data);
MusicType LoadMusicStream(const char *filename);
void UnloadMusicStream(MusicType music);
void PlayMusicStream(MusicType music);
void StopMusicStream(MusicType music);
void PauseMusicStream(MusicType music);
void ResumeMusicStream(MusicType music);
bool IsMusicStreamPlaying(MusicType music);
void UpdateMusicStream(MusicType);
void SetMusicVolume(MusicType music, float volume);
void SetMusicPitch(MusicType music, float pitch);
void SetMusicPan(MusicType music, float pan);
float GetMusicTimePlayed(MusicType music);
float GetMusicTimeLength(MusicType music);
void SeekMusicStream(MusicType music, float position);

AudioStreamType LoadAudioStream(unsigned int sample_rate,
                                unsigned int sample_size,
                                unsigned int channels);
bool IsAudioStreamValid(AudioStreamType stream);
void UnloadAudioStream(AudioStreamType stream);
void PlayAudioStream(AudioStreamType stream);
void PauseAudioStream(AudioStreamType stream);
void ResumeAudioStream(AudioStreamType stream);
void StopAudioStream(AudioStreamType stream);
bool IsAudioStreamPlaying(AudioStreamType stream);
void SetAudioStreamCallback(AudioStreamType stream,
                            StreamFillCallback callback);
void SetAudioStreamVolume(AudioStreamType stream, float volume);
void SetAudioStreamPitch(AudioStreamType stream, float pitch);
void SetAudioStreamPan(AudioStreamType stream, float pan);

// RAII raw stream (sokol mixer counterpart of the raylib AudioStream).
class AudioStream {
 public:
  AudioStream() = default;
  AudioStream(int sample_rate, int channels, StreamFillCallback fill);
  ~AudioStream();
  AudioStream(const AudioStream &) = delete;
  AudioStream &operator=(const AudioStream &) = delete;
  AudioStream(AudioStream &&other) noexcept;
  AudioStream &operator=(AudioStream &&other) noexcept;

  bool open(int sample_rate, int channels, StreamFillCallback fill);
  void close();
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

SoundType load_sound_from_samples(std::span<const float> samples,
                                  int sample_rate, int channels = 1);

// 16-bit PCM WAV via plain file I/O, so it works on every backend.
bool export_wav(const char *path, std::span<const float> samples,
                int sample_rate, int channels = 1);

namespace synth {

// Synthesized beep: a sine at freq Hz for seconds, with a short attack and
// release envelope so it clicks less. Returns a SoundType the caller owns
// (UnloadSound when done); the audio device must already be initialised.
// Non-positive inputs return an empty sound without touching audio.
SoundType beep(float freq, float seconds);

} // namespace synth

} // namespace afterhours

#ifndef AH_COMPILED
#include "audio_helpers_impl.h"
#endif

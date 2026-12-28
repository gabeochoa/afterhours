// Audio lifecycle and playback parity: device init, WAV decode, sound and
// music playback state, callback streams, master volume. The sokol variant
// additionally drives the mixer callback directly so mixing is verified
// even without an audio device.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

#include "../src/plugins/audio_helpers.h"
#include "../src/plugins/files.h"

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static int stream_calls = 0;
static void fill_tone(void *buffer, unsigned int frames) {
  stream_calls++;
  float *out = static_cast<float *>(buffer);
  for (unsigned int i = 0; i < frames; i++)
    out[i] = 0.5f;
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("audio_engine_test");

  afterhours::InitAudioDevice();
  const bool ready = afterhours::IsAudioDeviceReady();
  std::printf("  audio device ready: %d\n", ready ? 1 : 0);

  // WAV round-trip through export_wav -> LoadWave.
  std::vector<float> tone(4410);
  for (size_t i = 0; i < tone.size(); i++)
    tone[i] = std::sin(2.f * PI * 440.f * i / 44100.f) * 0.5f;
  const auto wav_path =
      std::filesystem::temp_directory_path() / "ah_audio_test.wav";
  check(afterhours::export_wav(wav_path.string().c_str(), tone, 44100, 1),
        "export_wav writes");
  WaveType wave = afterhours::LoadWave(wav_path.string().c_str());
  check(wave.frameCount == 4410 && wave.sampleRate == 44100 &&
            wave.channels == 1,
        "LoadWave parses header");
  SoundType from_wave = afterhours::LoadSoundFromWave(wave);
  afterhours::UnloadWave(wave);

  SoundType sound = afterhours::LoadSound(wav_path.string().c_str());
#ifdef AFTER_HOURS_SOKOL
  check(sound.id != 0, "LoadSound returns a handle");
#else
  check(sound.stream.buffer != nullptr, "LoadSound returns a handle");
#endif
  SoundType empty = afterhours::LoadSound("/nonexistent/nope.wav");
  (void)empty;

  SoundType alias = afterhours::LoadSoundAlias(sound);
  afterhours::PlaySound(sound);
  if (ready)
    check(afterhours::IsSoundPlaying(sound), "sound plays after PlaySound");
  afterhours::PauseSound(sound);
  if (ready)
    check(!afterhours::IsSoundPlaying(sound), "paused sound reports not playing");
  afterhours::ResumeSound(sound);
  afterhours::StopSound(sound);
  if (ready)
    check(!afterhours::IsSoundPlaying(sound), "stopped sound reports not playing");
  afterhours::SetSoundPitch(sound, 1.5f);
  afterhours::SetSoundPan(sound, 0.25f);
  afterhours::SetSoundVolume(sound, 0.5f);
  afterhours::UnloadSoundAlias(alias);
  afterhours::UnloadSound(sound);
  afterhours::UnloadSound(from_wave);

  // Music: length/seek/time from the same WAV.
  MusicType music = afterhours::LoadMusicStream(wav_path.string().c_str());
  check(afterhours::GetMusicTimeLength(music) > 0.09f &&
            afterhours::GetMusicTimeLength(music) < 0.11f,
        "music length matches 4410 frames at 44.1kHz");
  afterhours::PlayMusicStream(music);
  afterhours::SeekMusicStream(music, 0.05f);
  check(afterhours::GetMusicTimePlayed(music) > 0.04f, "seek moves playhead");
  afterhours::SetMusicPitch(music, 1.25f);
  afterhours::SetMusicPan(music, 0.75f);
  afterhours::PauseMusicStream(music);
  afterhours::ResumeMusicStream(music);
  afterhours::StopMusicStream(music);
  afterhours::UnloadMusicStream(music);

  // Callback stream.
  stream_calls = 0;
  AudioStream stream(44100, 1, &fill_tone);
  check(stream.valid(), "callback stream opens");
  stream.start();
  check(stream.is_playing() || !ready, "stream reports playing");
  stream.stop();
  stream.close();
  check(!stream.valid(), "closed stream invalid");

#ifdef AFTER_HOURS_SOKOL
  // Drive the mixer directly: a playing sound must land in the buffer.
  {
    SoundType s = afterhours::LoadSound(wav_path.string().c_str());
    afterhours::PlaySound(s);
    std::vector<float> buf(128 * 2, 0.f);
    audio_detail::stream_cb(buf.data(), 128, 2);
    float peak = 0;
    for (float v : buf)
      peak = std::max(peak, std::abs(v));
    check(peak > 0.1f, "mixer outputs the playing sound");
    afterhours::StopSound(s);
    std::fill(buf.begin(), buf.end(), 0.f);
    audio_detail::stream_cb(buf.data(), 128, 2);
    peak = 0;
    for (float v : buf)
      peak = std::max(peak, std::abs(v));
    check(peak == 0.f, "mixer is silent after stop");
    afterhours::UnloadSound(s);
  }
#endif

  afterhours::SetMasterVolume(0.5f);
  check(std::abs(afterhours::GetMasterVolume() - 0.5f) < 0.001f, "master volume sticks");
  afterhours::SetMasterVolume(1.f);
  afterhours::SetAudioStreamBufferSizeDefault(2048);

  afterhours::CloseAudioDevice();
  check(!afterhours::IsAudioDeviceReady(), "device closes");
  std::filesystem::remove(wav_path);

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

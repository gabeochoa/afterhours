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
#include "../src/plugins/sound_system.h"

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

  // The plugin, not just the wrappers. Wrapper tests missed a silent
  // plugin for a whole collection: nearly every sound_system call was
  // raylib-gated, so a sokol game got no aliases, bus volumes that did
  // nothing, and no sound. Constant samples, so a peak is a number.
  {
    const std::vector<float> constant(44100 * 3, 0.5f);
    const auto long_path =
        std::filesystem::temp_directory_path() / "ah_audio_plugin_test.wav";
    check(afterhours::export_wav(long_path.string().c_str(), constant, 44100,
                                 1),
          "plugin fixture writes");
    auto &sounds = sound_system::SoundLibrary::get();
    sounds.load_pool(long_path.string().c_str(), "plug", 2);
    check(sounds.contains("plug") && sounds.contains("plug_a0") &&
              sounds.contains("plug_a1"),
          "load_pool makes aliases on this backend");
    sounds.set_bus_volume("effects", 0.5f);
    sounds.play("plug");
    check(sounds.is_playing("plug") || !ready, "plugin sound plays");
#ifdef AFTER_HOURS_SOKOL
    const auto mix = [] {
      std::vector<float> buf(256 * 2, 0.f);
      audio_detail::stream_cb(buf.data(), 256, 2);
      float left = 0, right = 0;
      for (int i = 0; i < 256; ++i) {
        left = std::max(left, std::abs(buf[2 * i]));
        right = std::max(right, std::abs(buf[2 * i + 1]));
      }
      return std::pair{left, right};
    };
    // 0.5 samples * 0.5 bus * cos(pi/4) centre pan.
    auto [left, right] = mix();
    check(std::abs(left - 0.1768f) < 0.01f && std::abs(right - left) < 0.001f,
          "bus volume reaches the sokol mixer, centred");
    sounds.pause("plug");
    check(mix().first == 0.f, "plugin pause silences the mixer");
    sounds.resume("plug");
    check(mix().first > 0.1f, "plugin resume brings it back");
    sounds.set_bus_volume("effects", 0.f);
    check(mix().first == 0.f, "a zero bus is silent, not ignored");
    sounds.set_bus_volume("effects", 1.f);
    sounds.stop("plug");
    check(mix().first == 0.f, "plugin stop silences the mixer");

    // Logical pan 1 is right on every backend; only the conversion differs.
    sounds.play_loaded("plug", 1.f, 1.f);
    auto [pan_left, pan_right] = mix();
    check(pan_left < 0.001f && pan_right > 0.4f,
          "logical hard right lands in the right channel");
    sounds.stop("plug");

    // An alias is a real second voice, and a spatial voice plays too.
    sounds.play("plug_a0");
    check(mix().first > 0.1f, "a pool alias sounds");
    sounds.stop("plug_a0");
    sound_system::set_listener(sound_system::Listener{});
    auto voice = sound_system::play_voice_at("plug", Vector3Type{0.f, 0.f, -2.f});
    check(voice.valid() && mix().first > 0.01f, "a spatial voice sounds");
    voice.pause();
    check(mix().first == 0.f, "and pauses");
    voice.stop();

    auto &music_lib = sound_system::MusicLibrary::get();
    music_lib.load(long_path.string().c_str(), "theme");
    music_lib.play("theme");
    check(music_lib.is_playing("theme") && mix().first > 0.1f,
          "plugin music reaches the mixer");
    music_lib.set_bus_volume("music", 0.f);
    check(mix().first == 0.f, "the music bus works too");
    music_lib.stop("theme");
    music_lib.set_bus_volume("music", 1.f);
#else
    sounds.stop("plug");
    sounds.set_bus_volume("effects", 1.f);
#endif
    std::filesystem::remove(long_path);
  }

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

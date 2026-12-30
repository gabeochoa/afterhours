// Audio lifecycle and playback parity: device init, WAV decode, sound and
// music playback state, callback streams, master volume. The sokol variant
// additionally drives the mixer callback directly so mixing is verified
// even without an audio device.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <utility>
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

#ifdef AFTER_HOURS_SOKOL
static int ramp_next = 0;
static void fill_ramp(void *buffer, unsigned int frames) {
  float *out = static_cast<float *>(buffer);
  for (unsigned int i = 0; i < frames; i++)
    out[i] = static_cast<float>(ramp_next++) * 0.01f;
}
static int processor_a_calls = 0;
static void processor_a(void *, unsigned int) { processor_a_calls++; }
static void processor_b(void *, unsigned int) {}

// Mixer and transport checks that need no device: main runs these after
// closing it, so the only stream_cb calls are the ones made here.
static void sokol_mixer_checks(const char *wav_path) {
  audio_detail::engine().device_rate = 44100;
  afterhours::SetMasterVolume(1.f);
  std::vector<float> buf(5000 * 2, 0.f);

  // The ramp value names its source frame, and the expectations span two
  // blocks: filling only the frames one block reads is not enough, because
  // the next block advances by frames * step from where the last began.
  {
    const auto ramp_is = [&](std::initializer_list<int> expected) {
      int i = 0;
      for (int frame : expected)
        if (std::abs(buf[2 * i++] - frame * 0.01f * 0.7071f) >= 0.001f)
          return false;
      return true;
    };
    const auto open_ramp = [&](unsigned int rate, float pitch = 1.f) {
      ramp_next = 0;
      auto stream = afterhours::LoadAudioStream(rate, 32, 1);
      afterhours::SetAudioStreamCallback(stream, &fill_ramp);
      afterhours::SetAudioStreamPitch(stream, pitch);
      afterhours::PlayAudioStream(stream);
      return stream;
    };
    // Twice the device rate, four frames at a time: 0 2 4 6, then 8 10
    // 12 14. A block that restarted its phase would read 7 9 11 13 next.
    auto stream = open_ramp(88200);
    audio_detail::stream_cb(buf.data(), 4, 2);
    check(ramp_is({0, 2, 4, 6}) && ramp_next == 7,
          "fast stream reads every other source frame");
    audio_detail::stream_cb(buf.data(), 4, 2);
    check(ramp_is({8, 10, 12, 14}) && ramp_next == 15,
          "fast stream phase carries across blocks");
    afterhours::UnloadAudioStream(stream);

    // Half the device rate in odd blocks, where the half frame matters:
    // 0 0 1 1 2, then 2 3 3 4 4.
    stream = open_ramp(22050);
    audio_detail::stream_cb(buf.data(), 5, 2);
    check(ramp_is({0, 0, 1, 1, 2}) && ramp_next == 3,
          "slow stream repeats source frames");
    audio_detail::stream_cb(buf.data(), 5, 2);
    check(ramp_is({2, 3, 3, 4, 4}) && ramp_next == 5,
          "slow stream phase carries across blocks");
    afterhours::UnloadAudioStream(stream);

    // Pitch moves the step the same way a rate does.
    stream = open_ramp(44100, 1.5f);
    audio_detail::stream_cb(buf.data(), 4, 2);
    check(ramp_is({0, 1, 3, 4}), "pitched stream steps by its pitch");
    audio_detail::stream_cb(buf.data(), 4, 2);
    check(ramp_is({6, 7, 9, 10}) && ramp_next == 11,
          "pitched stream phase carries across blocks");
    afterhours::UnloadAudioStream(stream);
  }

  // Detaching a processor that isn't attached must not silence the one
  // that is.
  {
    processor_a_calls = 0;
    afterhours::AttachAudioMixedProcessor(&processor_a);
    afterhours::DetachAudioMixedProcessor(&processor_b);
    audio_detail::stream_cb(buf.data(), 4, 2);
    check(processor_a_calls == 1,
          "detaching another processor keeps the attached one");
    afterhours::DetachAudioMixedProcessor(&processor_a);
    audio_detail::stream_cb(buf.data(), 4, 2);
    check(processor_a_calls == 1, "detaching the attached processor removes it");
  }

  // The RAII stream's format travels with a move, the way the raylib
  // stream's own fields do, and a close leaves no format behind.
  {
    AudioStream source(22050, 2, &fill_tone);
    AudioStream moved = std::move(source);
    check(moved.valid() && moved.sample_rate() == 22050 &&
              moved.channels() == 2,
          "moved stream keeps its format");
    check(source.sample_rate() == 0 && source.channels() == 0,
          "moved-from stream has no format");
    AudioStream assigned;
    assigned = std::move(moved);
    check(assigned.sample_rate() == 22050 && assigned.channels() == 2,
          "move-assigned stream keeps its format");
    assigned.close();
    check(!assigned.valid() && assigned.sample_rate() == 0 &&
              assigned.channels() == 0,
          "closed stream has no format");
  }

  // The WAV decoder refuses what it can't honestly decode instead of
  // reading past a truncated fmt chunk, returning an empty sound, or
  // playing a compressed format back as PCM noise.
  {
    const auto wav = [](int format, int bits, size_t data_bytes) {
      std::vector<std::uint8_t> b(44 + data_bytes, 0);
      const auto put = [&](size_t off, const char *text) {
        for (int i = 0; i < 4; i++) b[off + i] = text[i];
      };
      const auto u32 = [&](size_t off, std::uint32_t v) {
        for (int i = 0; i < 4; i++) b[off + i] = (v >> (8 * i)) & 0xff;
      };
      const auto u16 = [&](size_t off, int v) {
        b[off] = v & 0xff;
        b[off + 1] = (v >> 8) & 0xff;
      };
      put(0, "RIFF");
      put(8, "WAVE");
      put(12, "fmt ");
      u32(16, 16);
      u16(20, format);
      u16(22, 1);
      u32(24, 44100);
      u16(34, bits);
      put(36, "data");
      u32(40, static_cast<std::uint32_t>(data_bytes));
      return b;
    };
    audio_detail::DecodedAudio out;
    check(audio_detail::decode_wav(wav(1, 16, 4), out) &&
              out.samples.size() == 2,
          "plain PCM WAV still decodes");
    check(!audio_detail::decode_wav(wav(1, 16, 1), out),
          "WAV with no complete frame is refused");
    check(!audio_detail::decode_wav(wav(6, 8, 4), out),
          "compressed WAV is refused, not played as PCM");
    auto truncated = wav(1, 16, 4);
    truncated.resize(44);
    for (int i = 0; i < 4; i++) truncated[12 + i] = "junk"[i];
    for (int i = 0; i < 4; i++) truncated[36 + i] = "fmt "[i];
    truncated[40] = 16;
    check(!audio_detail::decode_wav(truncated, out),
          "truncated fmt chunk is refused");
  }

  // Handles the mixer cannot mix aren't registered as if they worked.
  {
    WaveType no_channels{};
    no_channels.sampleRate = 44100;
    no_channels.samples = {0.5f};
    check(afterhours::LoadSoundFromWave(no_channels).id == 0,
          "wave with no channels returns no sound");
    const std::vector<float> half_frame{0.5f};
    check(afterhours::load_sound_from_samples(half_frame, 44100, 2).id == 0,
          "samples with no complete frame return no sound");
    check(afterhours::LoadAudioStream(0, 32, 1).id == 0,
          "stream with no sample rate returns no stream");
    check(afterhours::LoadAudioStream(44100, 32, 0).id == 0,
          "stream with no channels returns no stream");
    check(synth::beep(std::numeric_limits<float>::infinity(), 0.1f).id == 0,
          "an infinite beep frequency returns no sound");
    check(synth::beep(440.f, std::numeric_limits<float>::infinity()).id == 0,
          "an infinite beep duration returns no sound");
    check(synth::beep(440.f, 1e9f).id == 0,
          "a beep duration past an int of frames returns no sound");
  }

  // Music transport: the update a host already pumps picks up a looping
  // change, and a finished stream can be played again.
  {
    MusicType toggled = afterhours::LoadMusicStream(wav_path);
    afterhours::PlayMusicStream(toggled);
    toggled.looping = false;
    afterhours::UpdateMusicStream(toggled);
    audio_detail::stream_cb(buf.data(), 5000, 2);
    check(!afterhours::IsMusicStreamPlaying(toggled),
          "looping switched off mid-play ends the stream");
    afterhours::UnloadMusicStream(toggled);

    MusicType replay = afterhours::LoadMusicStream(wav_path);
    replay.looping = false;
    afterhours::PlayMusicStream(replay);
    audio_detail::stream_cb(buf.data(), 5000, 2);
    check(!afterhours::IsMusicStreamPlaying(replay), "non-looping music ends");
    check(std::abs(afterhours::GetMusicTimePlayed(replay) -
                   afterhours::GetMusicTimeLength(replay)) < 0.001f,
          "finished music time does not run past its length");
    afterhours::PlayMusicStream(replay);
    audio_detail::stream_cb(buf.data(), 128, 2);
    check(afterhours::IsMusicStreamPlaying(replay),
          "a finished stream plays again");
    check(afterhours::GetMusicTimePlayed(replay) < 0.01f,
          "the replay starts from the beginning");
    afterhours::UnloadMusicStream(replay);
  }
}
#endif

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
#ifdef AFTER_HOURS_SOKOL
  sokol_mixer_checks(wav_path.string().c_str());
#endif
  std::filesystem::remove(wav_path);

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

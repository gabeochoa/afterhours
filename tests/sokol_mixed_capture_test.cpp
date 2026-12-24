// Mixed-audio capture against the real sokol mixer, driven by hand.
// No device is opened and nothing is heard: stream_cb is the exact code
// sokol_audio calls on its own thread, so a level measured here is a
// level a player would have been sent, master volume included.

#include <afterhours/src/plugins/audio_helpers.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

using namespace afterhours;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}
static void near(double actual, double expected, const char *what) {
  ++checks;
  if (std::abs(actual - expected) > 1e-4) {
    ++failures;
    std::printf("  FAIL: %s: expected %.6f got %.6f\n", what, expected,
                actual);
  }
}

static SoundType constant_sound(float level) {
  WaveType wave;
  wave.frameCount = 44100;
  wave.sampleRate = 44100;
  wave.sampleSize = 32;
  wave.channels = 1;
  wave.samples.assign(44100, level);
  return LoadSoundFromWave(wave);
}

static void mix(int frames) {
  std::vector<float> buf(static_cast<std::size_t>(frames) * 2, 0.f);
  audio_detail::stream_cb(buf.data(), frames, 2);
}

int main() {
  SoundType sound = constant_sound(0.5f);

  // An empty capture is not silence.
  check(start_mixed_capture(44100), "sokol capture starts with no device");
  auto stats = mixed_capture::recorder().stats();
  check(stats.frames == 0 && stats.peak == 0.f,
        "nothing mixed yet, nothing captured");
  check(stats.sample_rate == 44100 && stats.channels == 2,
        "the capture knows its rate and channels");

  PlaySound(sound);
  mix(4410);
  stats = mixed_capture::recorder().stats();
  check(stats.frames == 4410, "every mixed frame is captured");
  near(stats.peak, 0.5 * std::cos(3.14159265 / 4),
       "centred constant signal peaks at the pan law");
  near(stats.peak_left, stats.peak_right, "centred means both channels");
  near(stats.rms, stats.peak, "a constant signal's RMS is its level");

  // Hard right, and the channels say so separately.
  StopSound(sound);
  SetSoundPan(sound, 1.f);
  check(start_mixed_capture(44100), "capture restarts clean");
  PlaySound(sound);
  mix(4410);
  stats = stop_mixed_capture();
  near(stats.peak_left, 0, "hard right leaves the left channel silent");
  near(stats.peak_right, 0.5, "and puts the whole signal right");
  near(stats.rms, 0.5 / std::sqrt(2.0), "RMS counts the silent channel");
  mix(4410);
  check(mixed_capture::recorder().stats().frames == 4410,
        "a stopped capture records nothing more");

  // The point of capturing after master: a muted game captures silence
  // with frames in it, instead of passing on the pre-master buffer.
  SetMasterVolume(0.f);
  check(start_mixed_capture(44100), "muted capture starts");
  PlaySound(sound);
  mix(4410);
  stats = stop_mixed_capture();
  check(stats.frames == 4410 && stats.peak == 0.f && stats.rms == 0.0,
        "master at zero captures real silence, frames and all");
  SetMasterVolume(1.f);

  // Bounded: overflow drops whole frames and counts them.
  SetSoundPan(sound, 0.5f);
  check(start_mixed_capture(100), "small capture starts");
  PlaySound(sound);
  mix(300);
  stats = stop_mixed_capture();
  check(stats.frames == 100 && stats.dropped_frames == 200,
        "overflow is counted, not stored or hidden");

  // A WAV a person can listen to, read back through the same decoder.
  const auto path =
      std::filesystem::temp_directory_path() / "ah_mixed_capture_test.wav";
  check(export_mixed_capture_wav(path.string().c_str()), "capture exports");
  WaveType back = LoadWave(path.string().c_str());
  check(back.frameCount == 100 && back.channels == 2 &&
            back.sampleRate == 44100,
        "the WAV carries the capture's shape");
  check(!back.samples.empty() && std::abs(back.samples[0] - 0.3536f) < 0.001f,
        "and its samples, to 16 bits");
  std::filesystem::remove(path);

  // A game's own mixed processor still sees its pre-master buffer.
  static int processed = 0;
  AttachAudioMixedProcessor(
      [](void *, unsigned int frames) { processed += static_cast<int>(frames); });
  check(start_mixed_capture(44100), "capture beside a processor starts");
  PlaySound(sound);
  mix(1000);
  stop_mixed_capture();
  check(processed == 1000, "capture does not clobber a mixed processor");
  check(mixed_capture::recorder().stats().frames == 1000,
        "and the processor does not starve the capture");
  DetachAudioMixedProcessor(nullptr);

  UnloadSound(sound);
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}

// Sound playback position, both halves. The raylib bookkeeping arithmetic
// runs against a fake clock (no raylib, no device, no sleeping); the
// sokol variant additionally drives the real mixer callback headless and
// reads the mixer's own playhead. Nothing here opens an audio device.

#include <afterhours/src/plugins/sound_playhead.h>

#include <cmath>
#include <cstdio>

#if defined(AFTER_HOURS_SOKOL) || defined(AFTER_HOURS_USE_SOKOL)
#include <afterhours/src/plugins/audio_helpers.h>
#include <vector>
#endif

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
  if (std::abs(actual - expected) > 1e-6) {
    ++failures;
    std::printf("  FAIL: %s: expected %.6f got %.6f\n", what, expected,
                actual);
  }
}

int main() {
  double now = 100.0;
  SoundPlayheads heads([&] { return now; });
  int a = 0, b = 0;

  check(heads.position(&a) == 0, "never played reads zero");
  heads.play(&a, 2.0);
  now += 0.5;
  near(heads.position(&a), 0.5, "half a second in");
  heads.pause(&a);
  now += 10.0;
  near(heads.position(&a), 0.5, "pause freezes it for as long as it lasts");
  heads.resume(&a);
  now += 0.25;
  near(heads.position(&a), 0.75, "resume continues from the pause");

  // Pitch is a slope: changing it bends from here, it does not jump.
  heads.set_pitch(&a, 2.f);
  near(heads.position(&a), 0.75, "a pitch change moves nothing by itself");
  now += 0.25;
  near(heads.position(&a), 1.25, "then time runs at the new pitch");
  now += 10.0;
  near(heads.position(&a), 2.0, "a finished sound reads its length");
  heads.resume(&a);
  now += 1.0;
  near(heads.position(&a), 2.0, "resuming a finished sound restarts nothing");

  heads.play(&a, 2.0);
  near(heads.position(&a), 0, "replay starts over");
  now += 0.25;
  near(heads.position(&a), 0.5,
       "the pitch set before the play belongs to that play");
  heads.stop(&a);
  now += 1.0;
  near(heads.position(&a), 0, "a stopped sound reads zero and stays there");

  heads.play(&b, 1.0);
  now += 0.5;
  near(heads.position(&b), 0.5, "sounds keep separate playheads");
  near(heads.position(&a), 0, "and do not move each other");
  heads.forget(&b);
  near(heads.position(&b), 0,
       "a forgotten buffer inherits nothing if reused");
  heads.play(nullptr, 1.0);
  near(heads.position(nullptr), 0, "a null identity is not tracked");

#ifdef AFTER_HOURS_SOKOL
  // One second of constant signal at the device rate, mixed by hand.
  WaveType wave;
  wave.frameCount = 44100;
  wave.sampleRate = 44100;
  wave.sampleSize = 32;
  wave.channels = 1;
  wave.samples.assign(44100, 0.5f);
  SoundType sound = LoadSoundFromWave(wave);
  check(sound.id != 0, "sokol sound registers");
  near(GetSoundTimeLength(sound), 1.0, "sokol length is frames over rate");
  near(GetSoundTimePlayed(sound), 0, "unplayed sokol sound reads zero");

  std::vector<float> buf(2 * 4410, 0.f);
  PlaySound(sound);
  near(GetSoundTimePlayed(sound), 0,
       "played but not yet mixed still reads zero");
  audio_detail::stream_cb(buf.data(), 4410, 2);
  near(GetSoundTimePlayed(sound), 0.1,
       "4410 mixed frames at 44.1kHz is a tenth of a second");
  PauseSound(sound);
  audio_detail::stream_cb(buf.data(), 4410, 2);
  near(GetSoundTimePlayed(sound), 0.1, "the mixer skips a paused voice");
  ResumeSound(sound);
  SetSoundPitch(sound, 2.f);
  audio_detail::stream_cb(buf.data(), 4410, 2);
  near(GetSoundTimePlayed(sound), 0.3, "pitch moves the real playhead faster");
  for (int i = 0; i < 10; ++i)
    audio_detail::stream_cb(buf.data(), 4410, 2);
  near(GetSoundTimePlayed(sound), 1.0,
       "finished clamps at the length, not past it");
  check(!IsSoundPlaying(sound), "and the voice has stopped");
  PlaySound(sound);
  StopSound(sound);
  near(GetSoundTimePlayed(sound), 0, "stop reads zero");
  UnloadSound(sound);
  near(GetSoundTimePlayed(sound), 0, "an unloaded sound answers safely");
  near(GetSoundTimeLength(sound), 0, "including its length");
#endif

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}

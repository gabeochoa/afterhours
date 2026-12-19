#include <afterhours/src/plugins/synth.h>

#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

using namespace afterhours::synth;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}

static float peak_of(const std::vector<float> &a, size_t lo = 0,
                     size_t hi = (size_t)-1) {
  hi = std::min(hi, a.size());
  float peak = 0.f;
  for (size_t i = lo; i < hi; ++i)
    peak = std::max(peak, std::fabs(a[i]));
  return peak;
}

static int zero_crossings(const std::vector<float> &a) {
  int n = 0;
  for (size_t i = 1; i < a.size(); ++i)
    if ((a[i - 1] < 0.f) != (a[i] < 0.f))
      ++n;
  return n;
}

static bool bounded(const std::vector<float> &a, float limit = 1.f) {
  if (a.empty())
    return false;
  for (float x : a)
    if (!std::isfinite(x) || std::fabs(x) > limit)
      return false;
  return true;
}

int main() {
  // Frequency content: a 440 Hz tone crosses zero about 880 times a second,
  // and an octave up crosses about twice as often.
  std::vector<float> a440 = tone(440.f, 0.5f, 0.f);
  std::vector<float> a880 = tone(880.f, 0.5f, 0.f);
  check(a440.size() == 22050, "tone length follows seconds");
  check(std::abs(zero_crossings(a440) - 440) <= 2, "440 Hz crossings");
  check(std::abs(zero_crossings(a880) - 2 * zero_crossings(a440)) <= 4,
        "octave doubles crossings");
  check(std::abs(zero_crossings(pluck(523.25f, 0.2f)) - 209) < 20,
        "pluck stays near its pitch");

  // Envelopes decay, and decay actually reaches near-silence.
  std::vector<float> tap = tone(700.f, 0.2f, 60.f);
  check(peak_of(tap, 0, tap.size() / 10) > peak_of(tap, tap.size() / 2) * 10.f,
        "tap decays");
  std::vector<float> p = pluck(PENTATONIC[0]);
  check(peak_of(p, 0, p.size() / 4) > peak_of(p, p.size() * 3 / 4) * 5.f,
        "pluck decays");
  check(std::fabs(p[0]) < 0.01f, "pluck attack starts near zero");
  std::vector<float> rustle = noise_burst();
  check(peak_of(rustle, 0, 100) < peak_of(rustle) &&
            peak_of(rustle, rustle.size() - 100) < peak_of(rustle),
        "noise burst fades at both ends");

  // Noise crosses zero. The donor's was unipolar, so this is the check
  // that would have caught it.
  float mean = 0.f;
  bool negative = false, positive = false;
  for (float x : rustle) {
    mean += x;
    negative |= x < -0.01f;
    positive |= x > 0.01f;
  }
  mean /= static_cast<float>(rustle.size());
  check(negative && positive && std::fabs(mean) < 0.05f,
        "noise is bipolar, not a DC hump");
  check(zero_crossings(noise_burst(0.09f, 22222, 1.f)) >
            zero_crossings(noise_burst(0.09f, 22222, 0.05f)),
        "smoothing darkens the noise");

  check(noise_burst() == rustle, "same seed, identical noise");
  check(noise_burst(0.09f, 1) != rustle, "a different seed differs");
  check(pluck(440.f) == pluck(440.f), "pluck is deterministic");

  // Arpeggio notes land at their starts; a simultaneous ding doesn't clip
  // even when the gain would push it past 1.
  const float freqs[3] = {523.25f, 659.25f, 783.99f};
  std::vector<float> arp = arpeggio(freqs, 0.07f, 0.6f, 5.f, 0.3f);
  check(bounded(arp, 0.9f) && peak_of(arp) > 0.1f, "arpeggio in bounds");
  check(peak_of(arp, 0, 100) < peak_of(arp, 3000, 9000),
        "arpeggio builds as notes arrive");
  const Note ding[2] = {{1318.51f, 0.f}, {1975.53f, 0.f}};
  check(bounded(melody(ding, 1.2f, 3.5f, 2.f), 0.9f + 1e-5f),
        "loud ding scales down instead of clipping");
  const Note late[1] = {{880.f, 0.1f}};
  std::vector<float> delayed = melody(late, 0.3f);
  check(peak_of(delayed, 0, 4410) == 0.f && peak_of(delayed, 4410) > 0.05f,
        "note start time is silent before it");

  for (float freq : PENTATONIC)
    check(bounded(pluck(freq), 0.5f + 1e-5f), "pentatonic plucks in bounds");
  check(bounded(tone(140.f, 0.03f, 120.f), 0.4f + 1e-5f), "tap in bounds");
  check(bounded(rustle, 0.5f), "noise in bounds");

  const float nan = std::numeric_limits<float>::quiet_NaN();
  check(tone(0.f, 1.f).empty() && tone(440.f, 0.f).empty() &&
            tone(nan, 1.f).empty() && pluck(-1.f).empty() &&
            noise_burst(-1.f).empty() && arpeggio({}, 0.07f, 1.f).empty(),
        "unusable inputs return no samples");
  const Note bad[2] = {{0.f, 0.f}, {nan, 0.f}};
  check(melody(bad, 1.f).empty(), "a melody of bad notes is empty");
  check(tone(440.f, 0.1f, 10.f, 22050).size() == 2205,
        "sample rate is honoured");

  // Limiter: the donor's caps, proved exactly rather than by ear.
  RateLimiter harvest{1.f / 12.f};
  int fired = 0;
  for (int frame = 0; frame < 600; ++frame) {
    if (harvest.try_fire())
      ++fired;
    harvest.tick(1.f / 60.f);
  }
  check(fired >= 115 && fired <= 121, "12/s cap over ten seconds of spam");
  RateLimiter sow{1.f / 10.f};
  check(sow.try_fire() && !sow.try_fire(), "second rapid action refused");
  sow.tick(0.05f);
  check(!sow.try_fire(), "still cooling down halfway");
  sow.tick(0.06f);
  check(sow.try_fire() && sow.played == 2, "limiter recovers");
  sow.tick(nan);
  sow.tick(-5.f);
  check(!sow.try_fire(), "bad dt doesn't free the limiter");

  ScaleLadder ladder;
  const int expected[7] = {0, 1, 2, 3, 4, 5, 0};
  bool walked = true;
  for (int i = 0; i < 7; ++i) {
    walked &= ladder.try_next() == expected[i];
    ladder.tick(1.f / 12.f);
  }
  check(walked, "ladder walks the scale and wraps");
  check(ladder.try_next() >= 0 && ladder.try_next() == -1,
        "ladder refuses while limited");
  ladder.tick(2.f);
  check(ladder.note_index == 0 && ladder.try_next() == 0,
        "a pause resets to the root");

  ScaleLadder steady;
  steady.try_next();
  steady.tick(1.f);
  check(steady.try_next() == 1, "a short pause keeps the place");
  ScaleLadder custom;
  custom.scale_size = 3;
  bool wrapped = true;
  const int small[4] = {0, 1, 2, 0};
  for (int i = 0; i < 4; ++i) {
    wrapped &= custom.try_next() == small[i];
    custom.tick(1.f);
  }
  check(wrapped, "ladder honours a smaller scale");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}

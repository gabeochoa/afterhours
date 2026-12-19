#include <afterhours/src/plugins/babble.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours::babble;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}

static std::vector<Vowel> vowels(const std::string &s) {
  std::vector<Vowel> out;
  for (const Event &e : plan(s, Voice{}).events)
    out.push_back(e.vowel);
  return out;
}

static float peak_of(const std::vector<float> &a) {
  float peak = 0.f;
  for (float x : a)
    peak = std::max(peak, std::fabs(x));
  return peak;
}

static bool all_finite(const std::vector<float> &a) {
  for (float x : a)
    if (!std::isfinite(x))
      return false;
  return !a.empty();
}

int main() {
  // Donor analysis checks, from voice_ah src/voice_test.cpp.
  check(vowels("Sister Agnes") == std::vector<Vowel>{EE, EH, AH, EH},
        "Sister Agnes vowel groups");
  check(vowels("moon") == std::vector<Vowel>{OO}, "moon is one OO");
  check(vowels("time").size() == 1, "silent final e");
  check(vowels("the").size() == 1, "final e sounds when it's the only vowel");
  check(vowels("yes").size() == 1, "leading y is a consonant");
  check(vowels("happy").size() == 2, "happy has two syllables");
  check(char_delay(',', 30) > char_delay('a', 30) * 2.9f, "comma pause");
  check(char_delay('.', 30) > char_delay(',', 30) * 1.9f, "period pause");

  Voice flat;
  flat.nudge = 0.f;
  Plan question = plan("are you there?", flat);
  check(question.events.back().semitones > question.events.front().semitones,
        "question pitch rises");
  Plan statement = plan("we are done.", flat);
  check(statement.events.back().semitones < statement.events.front().semitones,
        "statement pitch falls");
  Plan shout = plan("go NOW", flat);
  check(shout.events.back().gain > shout.events.front().gain,
        "all-caps word is louder");

  auto onset_kinds = [](const std::string &s, size_t ev) {
    std::vector<ConsonantKind> out;
    Plan p = plan(s, Voice{});
    for (const Consonant &c : p.events[ev].onset)
      out.push_back(c.kind);
    return out;
  };
  using K = ConsonantKind;
  check(onset_kinds("Sister", 0) == std::vector<K>{K::Fricative}, "S onset");
  check(onset_kinds("Sister", 1) == std::vector<K>({K::Fricative, K::Stop}),
        "si-ster legal pair");
  check(onset_kinds("Agnes", 0).empty(), "Agnes starts on a vowel");
  check(onset_kinds("Agnes", 1) == std::vector<K>{K::Nasal}, "ag-nes");
  check(onset_kinds("knee", 0) == std::vector<K>{K::Nasal}, "silent k");
  check(onset_kinds("city", 0) == std::vector<K>{K::Fricative}, "soft c");
  check(onset_kinds("cat", 0) == std::vector<K>{K::Stop}, "hard c");
  check(onset_kinds("yes", 0) == std::vector<K>{K::Glide}, "y glide");

  Voice some;
  some.mode = Mode::SomeConsonants;
  Plan sp = plan("Sister traveler", some);
  check(sp.events.size() >= 3 && sp.events[0].onset.size() == 1 &&
            sp.events[1].onset.empty() && sp.events[2].onset.size() == 1 &&
            sp.events[2].onset[0].kind == K::Stop,
        "some consonants keeps word starts only");
  Voice vowels_only;
  vowels_only.mode = Mode::Vowels;
  Plan vo = plan("Sister traveler", vowels_only);
  bool no_onsets = !vo.events.empty();
  for (const Event &e : vo.events)
    no_onsets &= e.onset.empty();
  check(no_onsets, "vowels only has no onsets");

  auto energy_before_vowel = [](float level) {
    Voice v;
    v.consonants = level;
    Plan p = plan("sa", v);
    std::vector<float> a = render(p, v);
    float m = 0.f;
    for (size_t i = 0; i < (size_t)(p.events[0].time * SAMPLE_RATE); i++)
      m = std::max(m, std::fabs(a[i]));
    return m;
  };
  check(energy_before_vowel(0.f) == 0.f, "no consonants, no pre-vowel sound");
  check(energy_before_vowel(1.f) > 0.05f, "consonant sounds before vowel");

  {
    Voice v;
    Plan p = plan("apa", v);
    std::vector<float> a = render(p, v);
    float gap = 0.f, vowel = 0.f;
    size_t t = (size_t)(p.events[1].time * SAMPLE_RATE);
    for (size_t i = t - 600; i < t - 100; i++)
      gap = std::max(gap, std::fabs(a[i]));
    for (size_t i = t; i < t + 2000; i++)
      vowel = std::max(vowel, std::fabs(a[i]));
    check(vowel > 0.f && gap < 0.01f * vowel, "stop silences the tail");
  }

  Voice animalese;
  animalese.style = Style::Animalese;
  Plan ap = plan("hi cat", animalese);
  check(ap.events.size() == 5 && ap.events[0].onset.size() == 1 &&
            ap.events[1].onset.empty(),
        "animalese blips every letter");
  Voice wah;
  wah.style = Style::WahWah;
  Plan wp = plan("Sister traveler", wah);
  bool wah_bare = !wp.events.empty();
  for (const Event &e : wp.events)
    wah_bare &= e.onset.empty();
  check(wah_bare, "wah-wah has no consonants");

  Voice singing;
  singing.sing = 1.f;
  singing.nudge = 3.f;
  Plan sing_plan = plan("Hello there, how ARE you today?", singing);
  bool on_scale = !sing_plan.events.empty();
  for (const Event &e : sing_plan.events) {
    float r = std::fmod(std::fmod(e.semitones, 12.f) + 12.f, 12.f);
    bool hit = false;
    for (float note : {0.f, 2.f, 4.f, 7.f, 9.f, 12.f})
      hit |= std::fabs(r - note) < 1e-3f;
    on_scale &= hit;
  }
  check(on_scale, "sing-song lands on the pentatonic scale");

  Voice stressed;
  stressed.stress = 1.f;
  stressed.intonation = 0.f;
  Plan hp = plan("hello", stressed);
  check(hp.events.size() == 2 && hp.events[0].gain > hp.events[1].gain,
        "word stress leads");
  Plan bp = plan("boy", Voice{});
  check(bp.events.size() == 1 && bp.events[0].vowel == OH &&
            bp.events[0].glide_to == EE,
        "boy diphthong slides");

  for (Style st : {Style::Mumble, Style::Animalese, Style::WahWah}) {
    Voice v;
    v.style = st;
    v.glide = v.scoop = v.sing = v.stress = v.growl = v.chorus = 1.f;
    v.tone = 1.f;
    std::vector<float> a = render(plan("Hello there, traveler!", v), v);
    check(all_finite(a) && peak_of(a) > 0.5f &&
              peak_of(a) <= v.volume + 1e-4f,
          "extreme knobs stay finite and normalized");
  }

  // Determinism, including the seed.
  Voice seeded;
  seeded.seed = 7;
  std::vector<float> one = render(plan("Hello there, traveler!", seeded), seeded);
  std::vector<float> two = render(plan("Hello there, traveler!", seeded), seeded);
  check(!one.empty() && one == two, "same text and seed, identical samples");
  Voice other_seed = seeded;
  other_seed.seed = 8;
  check(render(plan("Hello there, traveler!", other_seed), other_seed) != one,
        "a different seed sounds different");
  check(peak_of(one) <= seeded.volume + 1e-4f, "no clipping at volume");
  Voice loud;
  loud.volume = 4.f;
  check(peak_of(render(plan("Hello!", loud), loud)) <= 1.f + 1e-4f,
        "volume past 1 clamps instead of clipping");

  // Reveal offsets: grapheme boundaries that cover the whole string.
  const std::string cjk = "\xE4\xBD\xA0\xE5\xA5\xBD\xE4\xB8\x96\xE7\x95\x8C";
  const std::string mixed = "caf\xC3\xA9 " + cjk +
                            " \xF0\x9F\x90\xB1\xF0\x9F\x87\xAF\xF0\x9F\x87"
                            "\xB5 e\xCC\x81!";
  Plan mp = plan(mixed, Voice{});
  bool boundaries = !mp.reveal.empty();
  size_t previous = 0;
  float previous_time = 0.f;
  for (const RevealStep &step : mp.reveal) {
    boundaries &= step.byte_end > previous;
    boundaries &= step.time >= previous_time;
    boundaries &= step.byte_end == mixed.size() ||
                  (static_cast<unsigned char>(mixed[step.byte_end]) & 0xC0) !=
                      0x80;
    previous = step.byte_end;
    previous_time = step.time;
  }
  check(boundaries, "reveal steps increase on UTF-8 boundaries");
  check(mp.reveal.back().byte_end == mixed.size(), "reveal covers the string");
  check(bytes_visible(mp, 0.f) == 0, "nothing visible before the lead-in");
  check(bytes_visible(mp, 100.f) == mixed.size(), "everything visible late");
  check(bytes_visible(mp, mp.reveal[3].time) == mp.reveal[3].byte_end,
        "bytes_visible matches a step");
  // The emoji, the flag, and e+combining-acute are one step each:
  // "café" 4, space, 4 CJK, space, cat, flag, space, é, ! = 15.
  check(mp.reveal.size() == 15, "one reveal step per grapheme");

  Plan punct = plan("ab,cd.ef", Voice{});
  auto gap = [&](size_t i) {
    return punct.reveal[i + 1].time - punct.reveal[i].time;
  };
  check(gap(2) > gap(0) * 2.5f, "comma pause beats a letter in the plan");
  check(gap(5) > gap(2) * 1.5f, "period pause beats a comma in the plan");

  check(plan(cjk, Voice{}).events.size() == 4, "one syllable per CJK char");
  check(plan(cjk, animalese).events.size() == 4, "animalese CJK blips");
  check(vowels("r\xC3\xA9sum\xC3\xA9") == vowels("resume"),
        "accents fold to base letters");
  Plan cjk_punct = plan(cjk + "\xE3\x80\x82" + cjk, Voice{});
  check(cjk_punct.reveal.size() == 9 &&
            cjk_punct.reveal[5].time - cjk_punct.reveal[4].time >
                (cjk_punct.reveal[1].time - cjk_punct.reveal[0].time) * 2.5f,
        "ideographic period pauses");

  // Empty, emoji-only, and invalid input.
  Plan empty = plan("", Voice{});
  check(empty.reveal.empty() && empty.events.empty() && empty.duration == 0.f &&
            render(empty, Voice{}).empty(),
        "empty text plans and renders empty");
  Plan emoji = plan("\xF0\x9F\x90\xB1\xF0\x9F\x90\xB6", Voice{});
  std::vector<float> silence = render(emoji, Voice{});
  check(emoji.reveal.size() == 2 && emoji.events.empty() &&
            peak_of(silence) == 0.f && !silence.empty(),
        "emoji reveal without sound");
  Plan broken = plan("hi \xFF\xFE there\xE4\xBD", Voice{});
  check(!broken.reveal.empty() &&
            broken.reveal.back().byte_end == std::string("hi \xFF\xFE there\xE4\xBD").size() &&
            all_finite(render(broken, Voice{})),
        "invalid and truncated UTF-8 still covers and renders");

  check(presets().size() >= 10, "donor presets came along");
  for (const Preset &preset : presets()) {
    Voice v;
    static_cast<Person &>(v) = preset.person;
    std::vector<float> a = render(plan("Hello there, traveler!", v), v);
    check(all_finite(a) && peak_of(a) > 0.5f && peak_of(a) <= v.volume + 1e-4f,
          preset.name);
  }

  Voice stopped;
  stopped.chars_per_sec = 0.f;
  Plan rescued = plan("hello", stopped);
  check(std::isfinite(rescued.duration) && rescued.duration > 0.f &&
            all_finite(render(rescued, stopped)),
        "zero chars_per_sec falls back instead of dividing by zero");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}

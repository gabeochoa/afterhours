#pragma once

// Dialogue babble as mono samples plus a typewriter reveal plan; playback
// belongs to the sound library (load_sound_from_samples / add_samples).

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "ui/text_units.h"

namespace afterhours::babble {

constexpr int SAMPLE_RATE = 44100;
constexpr float PI_F = 3.14159265358979f;

enum struct Mode { Vowels, SomeConsonants, ManyConsonants };
inline constexpr std::array<const char *, 3> MODE_NAMES = {
    "Vowels only", "Some consonants", "Many consonants"};

enum struct Style { Mumble, Animalese, WahWah };
inline constexpr std::array<const char *, 3> STYLE_NAMES = {
    "Mumble", "Animalese", "Wah-wah (Peanuts)"};

struct Person {
  float pitch_hz = 120.f;
  float tract = 1.0f; // formant scale; shorter tube = higher
  float mouth = 1.0f; // 1 = open, low = muttering
  float jitter = 0.03f;
  float wobble_hz = 0.f;
  float wobble_depth = 0.f;
  float nudge = 0.5f;
  float intonation = 3.f;
  float chars_per_sec = 30.f;
};

struct Synth {
  Style style = Style::Mumble;
  Mode mode = Mode::ManyConsonants;
  float consonants = 0.6f;
  float glide = 0.f;
  float scoop = 0.f;
  float sing = 0.f;
  float stress = 0.f;
  float tone = 0.5f; // 0 soft, 0.5 plain buzz, 1 brassy
  float growl = 0.f;
  float chorus = 0.f;
  float overlap = 1.25f;
  bool swell = true; // false = struck, decaying envelope
  float volume = 0.8f;
  std::uint32_t seed = 0;
};

struct Voice : Person, Synth {};

struct Preset {
  const char *name;
  Person person;
};

inline const std::vector<Preset> &presets() {
  static const std::vector<Preset> list = [] {
    std::vector<Preset> p;
    p.push_back({"Villager", Person{}});
    Person guard;
    guard.pitch_hz = 85.f;
    guard.tract = 0.9f;
    guard.intonation = 2.f;
    guard.chars_per_sec = 24.f;
    p.push_back({"Guard", guard});
    Person woman;
    woman.pitch_hz = 210.f;
    woman.tract = 1.17f;
    p.push_back({"Woman", woman});
    Person child;
    child.pitch_hz = 290.f;
    child.tract = 1.35f;
    child.intonation = 4.f;
    child.chars_per_sec = 36.f;
    p.push_back({"Child", child});
    Person pirate;
    pirate.pitch_hz = 100.f;
    pirate.mouth = 0.35f;
    pirate.nudge = 1.f;
    p.push_back({"Pirate", pirate});
    Person old_man;
    old_man.pitch_hz = 110.f;
    old_man.wobble_hz = 2.f;
    old_man.wobble_depth = 0.8f;
    old_man.chars_per_sec = 20.f;
    p.push_back({"Old man", old_man});
    Person old_woman = old_man;
    old_woman.pitch_hz = 190.f;
    old_woman.tract = 1.12f;
    p.push_back({"Old woman", old_woman});

    p.push_back({"Teacher", Person{.pitch_hz = 150.f, .tract = 1.1f,
                                   .intonation = 6.f, .chars_per_sec = 22.f}});

    auto villager = [&](const char *name, float pitch, float tract,
                        float speed, float intonation) -> Person & {
      p.push_back({name, Person{.pitch_hz = pitch, .tract = tract,
                                .intonation = intonation,
                                .chars_per_sec = speed}});
      return p.back().person;
    };
    villager("Normal", 260.f, 1.25f, 30.f, 3.f);
    villager("Peppy", 330.f, 1.35f, 38.f, 6.f).nudge = 1.5f;
    villager("Snooty", 230.f, 1.2f, 26.f, 2.f);
    villager("Sisterly", 200.f, 1.15f, 30.f, 3.f).jitter = 0.05f;
    villager("Lazy", 140.f, 1.0f, 20.f, 2.f).mouth = 0.7f;
    villager("Jock", 160.f, 1.0f, 34.f, 5.f);
    villager("Cranky", 95.f, 0.9f, 22.f, 1.5f).jitter = 0.06f;
    villager("Smug", 150.f, 1.05f, 26.f, 3.f);
    return p;
  }();
  return list;
}

enum Vowel { AH, EH, EE, OH, OO, UH, VOWEL_COUNT };
inline constexpr float FORMANTS[VOWEL_COUNT][3] = {
    {730, 1090, 2440},
    {530, 1840, 2480},
    {270, 2290, 3010},
    {500, 910, 2400},
    {300, 870, 2240},
    {640, 1190, 2390},
};

inline bool is_letter(char c) { return std::isalpha((unsigned char)c); }

inline bool is_vowel_at(std::string_view s, size_t i) {
  char c = (char)std::tolower((unsigned char)s[i]);
  if (c == 'y')
    return i > 0 && is_letter(s[i - 1]);
  return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u';
}

inline bool starts_vowel_group(std::string_view s, size_t i) {
  if (!is_vowel_at(s, i) || (i > 0 && is_vowel_at(s, i - 1)))
    return false;
  bool word_end = i + 1 >= s.size() || !is_letter(s[i + 1]);
  if (word_end && std::tolower((unsigned char)s[i]) == 'e' && i > 0 &&
      is_letter(s[i - 1])) {
    for (size_t j = i - 1; j > 0 && is_letter(s[j - 1]); j--)
      if (is_vowel_at(s, j - 1))
        return false;
  }
  return true;
}

inline Vowel vowel_for_letter(char c) {
  switch (std::tolower((unsigned char)c)) {
  case 'a': return AH;
  case 'e': return EH;
  case 'i': case 'y': return EE;
  case 'o': return OH;
  default: return UH;
  }
}

inline char lower_at(std::string_view s, size_t k) {
  return k < s.size() ? (char)std::tolower((unsigned char)s[k]) : '\0';
}

inline Vowel vowel_for_group(std::string_view s, size_t i) {
  char a = lower_at(s, i), b = lower_at(s, i + 1);
  if (a == 'o' && b == 'o')
    return OO;
  if ((a == 'e' && (b == 'e' || b == 'a')) || (a == 'i' && b == 'e'))
    return EE;
  if (a == 'a' && (b == 'i' || b == 'y'))
    return EH;
  if (a == 'o' && (b == 'u' || b == 'w'))
    return AH;
  return vowel_for_letter(a);
}

inline Vowel glide_target(std::string_view s, size_t i, Vowel start) {
  char a = lower_at(s, i), b = lower_at(s, i + 1);
  if ((a == 'a' || a == 'o') && (b == 'i' || b == 'y'))
    return EE;
  if (a == 'o' && (b == 'u' || b == 'w'))
    return OO;
  return start;
}

enum struct ConsonantKind { Stop, Fricative, Nasal, Glide, Aspirate };

struct Consonant {
  ConsonantKind kind;
  bool voiced = false;
  std::array<float, 3> shape{};
  float level = 0.f;
  float muffle = 0.f;
};

inline Consonant consonant_for(std::string_view tok) {
  using K = ConsonantKind;
  if (tok == "p") return {K::Stop, false, {250, 900, 2400}};
  if (tok == "b") return {K::Stop, true, {250, 900, 2400}};
  if (tok == "t") return {K::Stop, false, {250, 1800, 2700}};
  if (tok == "d") return {K::Stop, true, {250, 1800, 2700}};
  if (tok == "k") return {K::Stop, false, {250, 0, 0}};
  if (tok == "g") return {K::Stop, true, {250, 0, 0}};
  if (tok == "s") return {K::Fricative, false, {280, 1900, 3000}, 0.17f};
  if (tok == "z") return {K::Fricative, true, {280, 1900, 3000}, 0.2f};
  if (tok == "sh" || tok == "ch") return {K::Fricative, false, {300, 1600, 2300}, 0.2f};
  if (tok == "j") return {K::Fricative, true, {300, 1600, 2300}, 0.23f};
  if (tok == "f") return {K::Fricative, false, {300, 1000, 2300}, 0.13f};
  if (tok == "v") return {K::Fricative, true, {300, 1000, 2300}, 0.16f};
  if (tok == "th") return {K::Fricative, false, {320, 1300, 2500}, 0.16f};
  if (tok == "h") return {K::Aspirate};
  if (tok == "m") return {K::Nasal, true, {250, 900, 2200}, 0.19f, 0.8f};
  if (tok == "n") return {K::Nasal, true, {250, 1700, 2600}, 0.19f, 0.8f};
  if (tok == "l") return {K::Glide, true, {360, 1000, 2700}, 0.42f};
  if (tok == "r") return {K::Glide, true, {420, 1300, 1600}, 0.42f};
  if (tok == "w") return {K::Glide, true, {300, 610, 2200}, 0.32f};
  return {K::Glide, true, {260, 2300, 3000}, 0.42f};
}

inline std::vector<Consonant> onset_for(std::string_view s, size_t i,
                                        bool word_start_only = false) {
  size_t a = i;
  while (a > 0 && is_letter(s[a - 1]) && !is_vowel_at(s, a - 1))
    a--;
  std::string run;
  for (size_t k = a; k < i; k++)
    run += (char)std::tolower((unsigned char)s[k]);
  bool word_start = a == 0 || !is_letter(s[a - 1]);
  if (word_start_only && !word_start)
    return {};
  if (!word_start && run.size() > 1) {
    static const std::array<std::string_view, 22> pairs = {
        "tr", "pr", "br", "dr", "cr", "gr", "pl", "bl", "cl", "fl", "gl",
        "sl", "st", "sp", "sk", "sh", "ch", "th", "ph", "wh", "ck", "qu"};
    std::string tail = run.substr(run.size() - 2);
    bool keep = std::find(pairs.begin(), pairs.end(), tail) != pairs.end();
    run = keep ? tail : run.substr(run.size() - 1);
  }

  std::vector<std::string_view> toks;
  for (size_t k = 0; k < run.size(); k++) {
    std::string_view two = std::string_view(run).substr(k, 2);
    char next = k + 1 < run.size() ? run[k + 1]
                                   : (char)std::tolower((unsigned char)s[i]);
    if (two == "sh" || two == "ch" || two == "th") toks.push_back(two);
    else if (two == "ph") toks.push_back("f");
    else if (two == "wh") toks.push_back("w");
    else if (two == "ck") toks.push_back("k");
    else if (two == "qu") { toks.push_back("k"); toks.push_back("w"); }
    else if (two == "kn" || two == "gn") toks.push_back("n");
    else if (two == "wr") toks.push_back("r");
    else if (two == "gh") {}
    else {
      char c = run[k];
      if (c == 'c') toks.push_back(next == 'e' || next == 'i' || next == 'y' ? "s" : "k");
      else if (c == 'x') toks.push_back("z");
      else if (c == 'q') toks.push_back("k");
      else toks.push_back(std::string_view(run).substr(k, 1));
      continue;
    }
    k++;
  }
  if (word_start_only && toks.size() > 1)
    toks.resize(1);
  if (toks.size() > 2)
    toks.erase(toks.begin(), toks.end() - 2);

  std::vector<Consonant> out;
  for (std::string_view t : toks)
    out.push_back(consonant_for(t));
  return out;
}

inline bool is_phrase_end(char c) {
  return c == ',' || c == ';' || c == ':' || c == '.' || c == '?' ||
         c == '!' || c == '\n';
}

inline float char_delay(char c, float chars_per_sec) {
  float base = 1.f / chars_per_sec;
  if (c == ',' || c == ';' || c == ':')
    return base * 3.f;
  if (c == '.' || c == '?' || c == '!' || c == '\n')
    return base * 6.f;
  return base;
}

struct RNG {
  uint32_t state;
  explicit RNG(uint32_t seed) : state(seed ? seed : 0x9e3779b9u) {}
  float next() {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return (float)(state & 0xFFFFFFu) / (float)0x1000000u;
  }
  float range(float lo, float hi) { return lo + (hi - lo) * next(); }
};

struct Event {
  size_t unit_index;
  size_t byte_offset;
  float time;
  Vowel vowel;
  float semitones;
  float gain;
  std::vector<Consonant> onset = {};
  Vowel glide_to = AH;
};

// Silence first, so a word-initial consonant sounds before its vowel.
constexpr float LEAD_IN = 0.15f;

struct RevealStep {
  float time;
  size_t byte_end;
};

struct Plan {
  std::vector<RevealStep> reveal; // one step per grapheme, in order
  std::vector<Event> events;
  float duration = 0.f;
};

inline size_t bytes_visible(const Plan &p, float elapsed) {
  size_t bytes = 0;
  for (const RevealStep &step : p.reveal) {
    if (step.time > elapsed)
      break;
    bytes = step.byte_end;
  }
  return bytes;
}

inline std::uint32_t decode_codepoint(std::string_view s, size_t i) {
  const auto byte = [&](size_t k) {
    return k < s.size() ? static_cast<std::uint32_t>(
                              static_cast<unsigned char>(s[k]))
                        : 0u;
  };
  std::uint32_t c = byte(i);
  if (c < 0x80)
    return c;
  if ((c & 0xE0) == 0xC0)
    return ((c & 0x1F) << 6) | (byte(i + 1) & 0x3F);
  if ((c & 0xF0) == 0xE0)
    return ((c & 0x0F) << 12) | ((byte(i + 1) & 0x3F) << 6) |
           (byte(i + 2) & 0x3F);
  if ((c & 0xF8) == 0xF0)
    return ((c & 0x07) << 18) | ((byte(i + 1) & 0x3F) << 12) |
           ((byte(i + 2) & 0x3F) << 6) | (byte(i + 3) & 0x3F);
  return 0xFFFD;
}

// One analysis char per grapheme. Latin accents fold to their base letter,
// CJK/kana/hangul are one syllable each, everything else non-ASCII is a
// silent reveal step. This is babble, not pronunciation.
inline char fold_codepoint(std::uint32_t cp, bool &syllabic) {
  syllabic = false;
  if (cp < 0x80)
    return static_cast<char>(cp);
  switch (cp) {
  case 0x00A0: case 0x3000: return ' ';
  case 0x00A1: case 0xFF01: return '!';
  case 0x00BF: case 0xFF1F: return '?';
  case 0x2018: case 0x2019: return '\'';
  case 0x201C: case 0x201D: return '"';
  case 0x2013: case 0x2014: return '-';
  case 0x2026: case 0x3002: case 0xFF0E: return '.';
  case 0x3001: case 0xFF0C: return ',';
  case 0xFF1A: return ':';
  case 0xFF1B: return ';';
  default: break;
  }
  if ((cp >= 0x3040 && cp <= 0x30FF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
      (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7AF) ||
      (cp >= 0xFF66 && cp <= 0xFF9D)) {
    syllabic = true;
    return "aeiou"[cp % 5];
  }
  if (cp >= 0xC0 && cp <= 0xFF) {
    static constexpr std::string_view LATIN1 =
        "AAAAAAACEEEEIIIIDNOOOOO OUUUUYTsaaaaaaaceeeeiiiidnooooo ouuuuyty";
    return LATIN1[cp - 0xC0];
  }
  struct Range { std::uint32_t lo; std::uint32_t hi; char base; };
  static constexpr Range EXTENDED[] = {
      {0x100, 0x105, 'a'}, {0x106, 0x10D, 'c'}, {0x10E, 0x111, 'd'},
      {0x112, 0x11B, 'e'}, {0x11C, 0x123, 'g'}, {0x124, 0x127, 'h'},
      {0x128, 0x133, 'i'}, {0x134, 0x135, 'j'}, {0x136, 0x138, 'k'},
      {0x139, 0x142, 'l'}, {0x143, 0x14B, 'n'}, {0x14C, 0x153, 'o'},
      {0x154, 0x159, 'r'}, {0x15A, 0x161, 's'}, {0x162, 0x167, 't'},
      {0x168, 0x173, 'u'}, {0x174, 0x175, 'w'}, {0x176, 0x178, 'y'},
      {0x179, 0x17E, 'z'}, {0x17F, 0x17F, 's'}};
  for (const Range &r : EXTENDED)
    if (cp >= r.lo && cp <= r.hi)
      return r.base;
  return ' ';
}

inline Plan plan(std::string_view original, const Voice &v) {
  Plan out;
  if (original.empty())
    return out;
  // The donor's phonetics run on one char per grapheme, so byte offsets
  // never land inside a UTF-8 sequence.
  std::vector<ui::UnitSpan> units;
  ui::split_graphemes(original, units);
  std::string text;
  std::vector<bool> syllabic;
  text.reserve(units.size());
  for (const ui::UnitSpan &unit : units) {
    bool is_syllabic = false;
    text += fold_codepoint(decode_codepoint(original, unit.begin),
                           is_syllabic);
    syllabic.push_back(is_syllabic);
  }
  std::uint32_t hash = 2166136261u ^ (v.seed * 2654435761u);
  for (char c : original) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 16777619u;
  }
  RNG rng(hash);
  const float chars_per_sec =
      std::isfinite(v.chars_per_sec) && v.chars_per_sec > 0.f
          ? v.chars_per_sec
          : 30.f;
  float t = LEAD_IN;
  for (size_t i = 0; i < text.size(); i++) {
    out.reveal.push_back({t, units[i].end});
    if (v.style == Style::Animalese) {
      if (is_letter(text[i])) {
        if (is_vowel_at(text, i)) {
          Vowel a = vowel_for_letter(text[i]);
          out.events.push_back({i, units[i].begin, t, a, 0.f, 1.f, {}, a});
        } else {
          char c = lower_at(text, i);
          char tok[2] = {c == 'c' || c == 'q' ? 'k' : c == 'x' ? 'z' : c, 0};
          out.events.push_back({i, units[i].begin, t, EH, 0.f, 1.f,
                                {consonant_for(tok)}, EH});
        }
      }
    } else if (syllabic[i] || starts_vowel_group(text, i)) {
      Vowel a = vowel_for_group(text, i);
      std::vector<Consonant> onset;
      if (v.style == Style::Mumble && v.mode != Mode::Vowels)
        onset = onset_for(text, i, v.mode == Mode::SomeConsonants);
      out.events.push_back({i, units[i].begin, t, a, 0.f, 1.f, onset,
                            glide_target(text, i, a)});
    }
    t += char_delay(text[i], chars_per_sec);
  }
  out.duration = t;

  for (Event &e : out.events)
    e.semitones = rng.range(-v.nudge, v.nudge);

  size_t first = 0;
  while (first < out.events.size()) {
    size_t phrase_start_char = out.events[first].unit_index;
    size_t end_char = phrase_start_char;
    while (end_char < text.size() && !is_phrase_end(text[end_char]))
      end_char++;
    size_t last = first;
    while (last + 1 < out.events.size() &&
           out.events[last + 1].unit_index < end_char)
      last++;

    char end = end_char < text.size() ? text[end_char] : '.';
    bool ellipsis = end == '.' && end_char + 2 < text.size() &&
                    text[end_char + 1] == '.' && text[end_char + 2] == '.';
    size_t last_word_start = end_char;
    while (last_word_start > phrase_start_char &&
           !std::isspace((unsigned char)text[last_word_start - 1]))
      last_word_start--;

    size_t n = last - first + 1;
    for (size_t k = first; k <= last; k++) {
      Event &e = out.events[k];
      float p = n > 1 ? (float)(k - first) / (float)(n - 1) : 0.f;
      float tune = v.intonation * (0.5f - p);
      if (end == '?' && e.unit_index >= last_word_start)
        tune = v.intonation * 0.5f + 4.f * p;
      if (end == '!')
        tune += 3.f * (1.f - p);
      if (ellipsis)
        e.gain *= 1.f - 0.75f * p;
      e.semitones += tune;
    }
    first = last + 1;
  }

  for (Event &e : out.events) {
    size_t a = e.unit_index, b = e.unit_index;
    while (a > 0 && is_letter(text[a - 1]))
      a--;
    while (b < text.size() && is_letter(text[b]))
      b++;
    bool caps = b - a >= 2;
    for (size_t k = a; k < b && caps; k++)
      caps = std::isupper((unsigned char)text[k]);
    if (caps) {
      e.semitones += 4.f;
      e.gain *= 1.5f;
    }
  }

  auto word_start = [&](size_t k) {
    while (k > 0 && is_letter(text[k - 1]))
      k--;
    return k;
  };
  for (size_t k = 0; k < out.events.size() && v.stress > 0.f; k++) {
    Event &e = out.events[k];
    if (k == 0 || word_start(out.events[k - 1].unit_index) !=
                      word_start(e.unit_index)) {
      e.gain *= 1.f + 0.6f * v.stress;
      e.semitones += 1.5f * v.stress;
    }
  }

  for (Event &e : out.events) {
    float octave = 12.f * std::floor(e.semitones / 12.f);
    float best = 0.f;
    for (float note : {0.f, 2.f, 4.f, 7.f, 9.f, 12.f})
      if (std::fabs(e.semitones - octave - note) <
          std::fabs(e.semitones - octave - best))
        best = note;
    e.semitones += (octave + best - e.semitones) * v.sing;
  }
  return out;
}

// RBJ band-pass, 0 dB peak gain: one formant of the vocal tract.
struct Resonator {
  float b0 = 0, b2 = 0, a1 = 0, a2 = 0;
  float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  Resonator(float freq, float bandwidth) { set(freq, bandwidth); }
  void set(float freq, float bandwidth) {
    freq = std::min(freq, SAMPLE_RATE * 0.45f);
    float w0 = 2.f * PI_F * freq / SAMPLE_RATE;
    float alpha = std::sin(w0) * bandwidth / (2.f * freq);
    float a0 = 1.f + alpha;
    b0 = alpha / a0;
    b2 = -alpha / a0;
    a1 = -2.f * std::cos(w0) / a0;
    a2 = (1.f - alpha) / a0;
  }
  float step(float x) {
    float y = b0 * x + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = y;
    return y;
  }
};

inline float envelope(float t, float dur, bool swell) {
  float p = t / dur;
  if (!swell)
    return std::exp(-6.f * p) * std::min(1.f, t * 2000.f);
  if (p < 0.3f)
    return 0.5f - 0.5f * std::cos(PI_F * p / 0.3f);
  if (p < 0.6f)
    return 1.f;
  return 0.5f + 0.5f * std::cos(PI_F * (p - 0.6f) / 0.4f);
}

inline float smoothstep(float x) {
  x = std::clamp(x, 0.f, 1.f);
  return x * x * (3.f - 2.f * x);
}

inline float onset_seconds(const Consonant &c) {
  switch (c.kind) {
  case ConsonantKind::Stop: return c.voiced ? 0.025f : 0.04f;
  default: return 0.04f;
  }
}

constexpr float SNAP = 0.012f;
constexpr float POP = 0.003f;
constexpr float PUNCH = 0.8f;
constexpr float GLIDE = 0.012f;
constexpr float STOP_GLIDE = 0.005f;

inline constexpr float WAH_OPEN[VOWEL_COUNT] = {1500, 1100, 900, 1250, 700, 1000};
constexpr float WAH_CLOSED = 450.f;

inline float event_f0(const Event &e, const Voice &v) {
  return v.pitch_hz * std::pow(2.f, e.semitones / 12.f);
}

inline void render_grain(std::vector<float> &out, const Event &e, float dur,
                         const Voice &v, RNG &rng, float prev_f0) {
  float f0 = event_f0(e, v);
  bool wah = v.style == Style::WahWah;
  float glide = wah ? std::max(v.glide, 0.7f) : v.glide;
  float glide_from = prev_f0 > 0.f ? 12.f * std::log2(prev_f0 / f0) : 0.f;
  float tone = wah ? std::max(v.tone, 0.85f) : v.tone;

  auto formants_for = [&](Vowel vw) {
    const float *f = FORMANTS[vw];
    return std::array<float, 3>{
        f[0] * (0.55f + 0.45f * v.mouth) * v.tract,
        (1100.f + (f[1] - 1100.f) * (0.4f + 0.6f * v.mouth)) * v.tract,
        f[2] * v.tract};
  };
  std::array<float, 3> vowel = formants_for(e.vowel);
  std::array<float, 3> vowel_end = formants_for(e.glide_to);
  float g2 = 0.7f * (0.3f + 0.7f * v.mouth), g3 = 0.35f * v.mouth;

  std::vector<Consonant> onset;
  if (v.consonants > 0.f)
    onset = e.onset;
  float speed = std::isfinite(v.chars_per_sec) && v.chars_per_sec > 0.f
                    ? std::clamp(30.f / v.chars_per_sec, 0.6f, 1.f)
                    : 1.f;
  std::vector<float> seg_dur;
  float pre = 0.f;
  for (const Consonant &c : onset) {
    seg_dur.push_back(onset_seconds(c) * speed);
    pre += seg_dur.back();
  }
  if (pre > e.time) {
    for (float &d : seg_dur)
      d *= e.time / pre;
    pre = e.time;
  }

  auto shape_of = [&](const Consonant &c) {
    std::array<float, 3> t = vowel;
    if (c.kind == ConsonantKind::Aspirate)
      return t;
    if (c.kind == ConsonantKind::Stop) {
      t[0] = 250.f * v.tract;
      t[1] = c.shape[1] > 0.f ? c.shape[1] * v.tract : vowel[1] * 1.1f;
      return t;
    }
    for (int k = 0; k < 3; k++)
      t[k] = c.shape[k] * v.tract;
    return t;
  };
  const Consonant *last = onset.empty() ? nullptr : &onset.back();
  bool stop = last && last->kind == ConsonantKind::Stop;
  bool snap = last && last->kind != ConsonantKind::Aspirate;
  float carry = last && !stop ? last->level : 0.f;

  size_t start = (size_t)((e.time - pre) * SAMPLE_RATE);
  size_t len = (size_t)((pre + dur) * SAMPLE_RATE);
  if (out.size() < start + len)
    out.resize(start + len, 0.f);

  float seg_start = e.time - pre;
  for (size_t k = 0; k < onset.size(); k++) {
    if (onset[k].kind == ConsonantKind::Stop) {
      size_t a = (size_t)(seg_start * SAMPLE_RATE);
      size_t b = (size_t)((seg_start + seg_dur[k]) * SAMPLE_RATE);
      for (size_t i = a; i < b; i++)
        out[i] *= 1.f - smoothstep((float)(i - a) / (0.006f * SAMPLE_RATE));
    }
    seg_start += seg_dur[k];
  }

  std::array<float, 3> cur = onset.empty() ? vowel : shape_of(onset.front());
  Resonator r1(cur[0], 80.f), r2(cur[1], 110.f), r3(cur[2], 160.f);
  auto formants = [&](float x, float muffle) {
    return r1.step(x) + (1.f - muffle) * (g2 * r2.step(x) + g3 * r3.step(x));
  };
  const float chase = 1.f - std::exp(-32.f / (SAMPLE_RATE * GLIDE));
  const float chase_fast = 1.f - std::exp(-32.f / (SAMPLE_RATE * STOP_GLIDE));
  Resonator mute(WAH_CLOSED * v.tract, 250.f), body(2.f * f0, 200.f);

  const float soft_k = 1.f - std::exp(-2.f * PI_F * 2.f * f0 / SAMPLE_RATE);

  float phase = 0.f, phase2 = 0.f, period_jitter = 0.f, soft = 0.f;
  bool odd_pulse = false;
  for (size_t n = 0; n < len; n++) {
    float u = (float)n / SAMPLE_RATE - pre;
    const Consonant *c = nullptr;
    float t = 0.f;
    if (u < 0.f) {
      size_t k = 0;
      float seg_start = -pre;
      while (k + 1 < onset.size() && u >= seg_start + seg_dur[k])
        seg_start += seg_dur[k++];
      c = &onset[k];
      t = u - seg_start;
    }
    if (n % 32 == 0) {
      std::array<float, 3> target =
          c ? shape_of(*c) : (u > 0.45f * dur ? vowel_end : vowel);
      float rate = stop && !c ? chase_fast : chase;
      for (int k = 0; k < 3; k++)
        cur[k] += (target[k] - cur[k]) * rate;
      r1.set(cur[0], 80.f);
      r2.set(cur[1], 110.f);
      r3.set(cur[2], 160.f);
      if (wah) {
        float open = u >= 0.f ? envelope(u, dur, true) : 0.f;
        mute.set((WAH_CLOSED + (WAH_OPEN[e.vowel] - WAH_CLOSED) * open) * v.tract,
                 250.f);
      }
    }

    float since = (float)n / SAMPLE_RATE;
    float bend = v.wobble_depth * std::sin(2.f * PI_F * v.wobble_hz * (e.time + u));
    if (glide > 0.f)
      bend += glide_from * (1.f - smoothstep(since / (glide * 0.08f)));
    if (v.scoop > 0.f)
      bend -= 3.f * v.scoop * (1.f - smoothstep(since / 0.05f));
    float freq = f0 * std::pow(2.f, bend / 12.f);
    phase += freq * (1.f + period_jitter) / SAMPLE_RATE;
    if (phase >= 1.f) {
      phase -= 1.f;
      period_jitter = rng.range(-v.jitter, v.jitter);
      odd_pulse = !odd_pulse;
    }
    float buzz = 1.f - 2.f * phase;
    if (v.chorus > 0.f) {
      phase2 += freq * (1.f + 0.03f * v.chorus) / SAMPLE_RATE;
      phase2 -= std::floor(phase2);
      buzz = (buzz + v.chorus * (1.f - 2.f * phase2)) / (1.f + v.chorus);
    }
    if (odd_pulse)
      buzz *= 1.f - v.growl;
    soft += (buzz - soft) * soft_k;
    if (tone < 0.5f)
      buzz = soft + (buzz - soft) * tone * 2.f;
    else
      buzz += (std::tanh(3.f * buzz) / std::tanh(3.f) - buzz) * (tone - 0.5f) * 2.f;

    float s = 0.f;
    if (!c) {
      float env = envelope(u, dur, v.swell);
      if (snap && v.swell && u < 0.3f * dur)
        env = smoothstep(u / (stop ? POP : SNAP));
      if (stop)
        env *= 1.f + PUNCH * v.consonants * std::exp(-u / 0.015f);
      if (carry > 0.f && v.swell)
        env = std::max(env, carry * v.consonants * (1.f - u / SNAP));
      s = (wah ? mute.step(buzz) + 0.5f * body.step(buzz) : formants(buzz, 0.f)) *
          env;
    } else if (c->kind == ConsonantKind::Stop) {
      s = c->voiced ? r1.step(buzz) * 0.03f * v.consonants : 0.f;
    } else {
      s = formants(buzz, c->muffle) * c->level * v.consonants *
          smoothstep(t / 0.01f);
    }
    out[start + n] += s * e.gain;
  }
}

// Mono float samples in [-1, 1] at SAMPLE_RATE. Pass the Voice plan() saw.
inline std::vector<float> render(const Plan &p, const Voice &v) {
  std::vector<float> out((size_t)(p.duration * SAMPLE_RATE), 0.f);
  RNG rng(0x5eed1234u ^ (v.seed * 2654435761u));

  float overlap = v.style == Style::Animalese ? std::min(v.overlap, 1.f) : v.overlap;
  for (size_t i = 0; i < p.events.size(); i++) {
    float gap = i + 1 < p.events.size()
                    ? p.events[i + 1].time - p.events[i].time
                    : 0.15f;
    float dur = std::clamp(gap * overlap, 0.04f, 0.35f);

    float prev_f0 = i > 0 && p.events[i].time - p.events[i - 1].time < 0.35f
                        ? event_f0(p.events[i - 1], v)
                        : 0.f;
    render_grain(out, p.events[i], dur, v, rng, prev_f0);
  }
  float peak = 0.f;
  for (float s : out)
    peak = std::max(peak, std::fabs(s));
  const float volume =
      std::isfinite(v.volume) ? std::clamp(v.volume, 0.f, 1.f) : 0.8f;
  if (peak > 0.f)
    for (float &s : out)
      s *= volume / peak;
  return out;
}

}  // namespace afterhours::babble

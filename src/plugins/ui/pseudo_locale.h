#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "ui_core_components.h"

namespace afterhours {
namespace ui {

// Pseudo-localization for layout stress. Real translations run longer than
// the source and some run right to left; shipping a screen that only ever
// saw its own short LTR strings is how clipped labels and crushed buttons
// reach users. These built-in fake languages let a developer flip every
// label in the app at once and watch what breaks:
//
//   DoubleWords  "Save changes" -> "Save changes Save changes"
//   RtlWords     "the quick fox" -> "fox quick the", and labels whose
//                alignment was never set align right instead of left.
//                Layout mirrors with the text: row order reverses,
//                start padding/margin swap, and an absolutely
//                positioned element anchors from the other side of its
//                parent, so whole columns swap places.
//
// The transform runs where labels are built (apply_label), on the config's
// original text each frame, so measurement, wrapping and overflow all see
// the stressed string, and turning the mode off restores the original text
// exactly. Editable text (field values) is user data, not copy, and is not
// transformed; a label that displays user data after the fact (a posted
// message, initials, a count badge) opts out per component with
// with_pseudo_locale_exempt(), which also exempts it from RTL mirroring.
// TODO: make these normal locales instead of a separate PseudoLocale enum.
enum class PseudoLocale {
  None,
  DoubleWords,
  RtlWords,
};

namespace detail {

inline std::vector<std::string_view> split_words(std::string_view line) {
  std::vector<std::string_view> words;
  size_t i = 0;
  while (i < line.size()) {
    while (i < line.size() && line[i] == ' ')
      i++;
    const size_t start = i;
    while (i < line.size() && line[i] != ' ')
      i++;
    if (i > start)
      words.push_back(line.substr(start, i - start));
  }
  return words;
}

inline std::string pseudo_localize_line(std::string_view line,
                                        PseudoLocale mode) {
  if (mode == PseudoLocale::DoubleWords) {
    if (line.empty())
      return {};
    return std::string(line) + " " + std::string(line);
  }
  if (mode == PseudoLocale::RtlWords) {
    const auto words = split_words(line);
    std::string out;
    for (size_t i = words.size(); i-- > 0;) {
      if (!out.empty())
        out += ' ';
      out += words[i];
    }
    return out;
  }
  return std::string(line);
}

} // namespace detail

// Per line, so a multi-line label keeps its line count: hard breaks are
// structure, not copy.
[[nodiscard]] inline std::string pseudo_localize(std::string_view text,
                                                 PseudoLocale mode) {
  if (mode == PseudoLocale::None)
    return std::string(text);
  std::string out;
  size_t start = 0;
  while (true) {
    const size_t nl = text.find('\n', start);
    const std::string_view line =
        text.substr(start, nl == std::string_view::npos ? nl : nl - start);
    out += detail::pseudo_localize_line(line, mode);
    if (nl == std::string_view::npos)
      break;
    out += '\n';
    start = nl + 1;
  }
  return out;
}

// Where an access-key underline (byte index + grapheme byte length into
// `text`) lands after pseudo_localize rewrites the text, or -1 when it
// cannot be carried over. Doubling keeps the first copy in place, so the
// index survives on its line (later lines shift by the doubled lines
// before them). Word reversal moves the marked grapheme with its word;
// a grapheme that is not wholly inside one word (a marked space, a stale
// pair) has no faithful landing spot and drops to -1 rather than
// underlining whatever now sits at the old offset. The length never
// changes: the transform moves whole words, so the grapheme is intact.
[[nodiscard]] inline int pseudo_localize_underline_index(
    std::string_view text, int underline_index, int underline_length,
    PseudoLocale mode) {
  if (underline_index < 0)
    return underline_index;
  // Bounds first, in every mode: a pair that does not fit the text it
  // indexes (a directly-assigned shorter label is the usual cause) is
  // dropped here rather than carried into the renderer.
  if (underline_length <= 0 ||
      static_cast<size_t>(underline_index) >= text.size() ||
      static_cast<size_t>(underline_index) +
              static_cast<size_t>(underline_length) >
          text.size())
    return -1;
  if (mode == PseudoLocale::None)
    return underline_index;
  const size_t index = static_cast<size_t>(underline_index);
  const size_t length = static_cast<size_t>(underline_length);

  size_t line_start = 0;     // in `text`
  size_t new_line_start = 0; // in the localized text
  while (true) {
    const size_t nl = text.find('\n', line_start);
    const size_t line_end = nl == std::string_view::npos ? text.size() : nl;
    const std::string_view line = text.substr(line_start, line_end - line_start);
    if (index >= line_start && index < line_end) {
      const size_t in_line = index - line_start;
      if (in_line + length > line.size())
        return -1;
      if (mode == PseudoLocale::DoubleWords)
        return static_cast<int>(new_line_start + in_line);
      // RtlWords: find the word holding the whole grapheme.
      const auto words = detail::split_words(line);
      size_t reversed_offset = 0;
      for (size_t w = words.size(); w-- > 0;) {
        const size_t word_at =
            static_cast<size_t>(words[w].data() - line.data());
        if (in_line >= word_at &&
            in_line + length <= word_at + words[w].size())
          return static_cast<int>(new_line_start + reversed_offset +
                                   (in_line - word_at));
        reversed_offset += words[w].size() + 1; // word + joining space
      }
      return -1;
    }
    if (nl == std::string_view::npos)
      return -1;
    // Advance past this line in both texts. The localized length is what
    // pseudo_localize_line produces for it: doubled (empty stays empty)
    // or the words re-joined with single spaces.
    if (mode == PseudoLocale::DoubleWords) {
      new_line_start += (line.empty() ? 0 : line.size() * 2 + 1) + 1;
    } else {
      const auto words = detail::split_words(line);
      size_t joined = 0;
      for (size_t w = 0; w < words.size(); ++w)
        joined += words[w].size() + (w > 0 ? 1 : 0);
      new_line_start += joined + 1;
    }
    line_start = nl + 1;
  }
}

// Spans keep their colours: doubling appends a copy of the run list (the
// join carries a leading space on its first run), and RtlWords reverses
// the run order and the words inside each run.
[[nodiscard]] inline std::vector<TextSpan>
pseudo_localize_spans(const std::vector<TextSpan> &spans, PseudoLocale mode) {
  if (mode == PseudoLocale::None || spans.empty())
    return spans;
  if (mode == PseudoLocale::DoubleWords) {
    std::vector<TextSpan> out = spans;
    out.reserve(spans.size() * 2);
    for (size_t i = 0; i < spans.size(); i++) {
      TextSpan copy = spans[i];
      if (i == 0)
        copy.text = " " + copy.text;
      out.push_back(std::move(copy));
    }
    return out;
  }
  std::vector<TextSpan> out;
  out.reserve(spans.size());
  for (size_t i = spans.size(); i-- > 0;) {
    TextSpan copy = spans[i];
    // An edge space separates this run from its neighbour; after the
    // reversal the neighbour is on the other side, so the space moves too.
    const bool lead = !copy.text.empty() && copy.text.front() == ' ';
    const bool trail = !copy.text.empty() && copy.text.back() == ' ';
    copy.text = pseudo_localize(copy.text, PseudoLocale::RtlWords);
    if (copy.text.empty())
      copy.text = spans[i].text;
    else {
      if (trail)
        copy.text = " " + copy.text;
      if (lead)
        copy.text += ' ';
    }
    out.push_back(std::move(copy));
  }
  return out;
}

} // namespace ui
} // namespace afterhours

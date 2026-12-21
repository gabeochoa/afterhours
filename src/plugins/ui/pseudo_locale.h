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

namespace detail {

// The text to build a label from, borrowed rather than copied when the
// mode changes nothing. pseudo_localize has to return a std::string, so
// its None answer is a fresh copy; a caller that asks every frame then
// pays a heap allocation per long label for a transform that is off
// (Hanabi's allocation gate measured exactly that, two copies per label
// because apply_label asked twice). Here None hands the original back by
// reference, and a real mode transforms once into the caller's storage.
// The storage must outlive the reference, which is why the caller owns it
// rather than this function hiding a static.
inline const std::string &localized_or_original(const std::string &text,
                                                PseudoLocale mode,
                                                std::string &storage) {
  if (mode == PseudoLocale::None)
    return text;
  storage = pseudo_localize(text, mode);
  return storage;
}

inline const std::vector<TextSpan> &
localized_spans_or_original(const std::vector<TextSpan> &spans,
                            PseudoLocale mode,
                            std::vector<TextSpan> &storage) {
  if (mode == PseudoLocale::None || spans.empty())
    return spans;
  storage = pseudo_localize_spans(spans, mode);
  return storage;
}

} // namespace detail

} // namespace ui
} // namespace afterhours

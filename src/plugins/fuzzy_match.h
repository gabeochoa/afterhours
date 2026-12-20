#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace afterhours::fuzzy {

// Byte offsets, [begin, end), on codepoint boundaries; runs merge.
struct Range {
  size_t begin = 0;
  size_t end = 0;
  bool operator==(const Range &) const = default;
};

struct Match {
  int score = 0;
  std::vector<Range> ranges;
};

namespace detail {

struct Codepoint {
  size_t begin;
  size_t end;
};

inline std::vector<Codepoint> codepoints(std::string_view text) {
  std::vector<Codepoint> out;
  for (size_t at = 0; at < text.size();) {
    size_t end = at + 1;
    while (end < text.size() &&
           (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80)
      ++end;
    out.push_back({at, end});
    at = end;
  }
  return out;
}

inline char fold(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

} // namespace detail

// Best subsequence alignment, not the greedy leftmost; only ASCII folds case.
inline std::optional<Match> match(std::string_view query, std::string_view text) {
  const auto wanted = detail::codepoints(query);
  const auto held = detail::codepoints(text);
  if (wanted.empty()) return Match{};
  if (held.size() < wanted.size()) return std::nullopt;
  const auto piece = [](std::string_view whole, detail::Codepoint at) {
    return whole.substr(at.begin, at.end - at.begin);
  };
  const auto same = [&](size_t i, size_t j) {
    const auto a = piece(query, wanted[i]);
    const auto b = piece(text, held[j]);
    return a == b || (a.size() == 1 && b.size() == 1 &&
                      detail::fold(a[0]) == detail::fold(b[0]));
  };
  const auto bonus = [&](size_t j) {
    if (j == 0) return 12;
    const auto before = piece(text, held[j - 1]);
    const auto here = piece(text, held[j]);
    if (before.size() == 1) {
      if (before[0] == '/') return 12;
      if (before[0] == ' ' || before[0] == '-' || before[0] == '_') return 10;
      if (before[0] == '.') return 8;
    }
    if (before.size() == 1 && here.size() == 1 && before[0] >= 'a' &&
        before[0] <= 'z' && here[0] >= 'A' && here[0] <= 'Z')
      return 10;
    if (before.size() == 1 &&
        !((before[0] >= 'a' && before[0] <= 'z') ||
          (before[0] >= 'A' && before[0] <= 'Z') ||
          (before[0] >= '0' && before[0] <= '9')))
      return 8;
    return 0;
  };

  constexpr int NONE = -1000000;
  const size_t n = wanted.size();
  const size_t m = held.size();
  std::vector<int> best((n + 1) * (m + 1) * 2, NONE);
  const auto cell = [&](size_t i, size_t j, bool run) -> int & {
    return best[(i * (m + 1) + j) * 2 + (run ? 1 : 0)];
  };
  for (size_t j = 0; j <= m; ++j) cell(n, j, false) = cell(n, j, true) = 0;
  for (size_t i = n; i-- > 0;) {
    for (size_t j = m; j-- > 0;) {
      for (const bool run : {false, true}) {
        int value = cell(i, j + 1, false);
        if (same(i, j) && cell(i + 1, j + 1, true) != NONE)
          value = std::max(value, (run ? 12 : 1) + bonus(j) +
                                      cell(i + 1, j + 1, true));
        cell(i, j, run) = value;
      }
    }
  }
  if (cell(0, 0, false) == NONE) return std::nullopt;

  Match out;
  out.score = cell(0, 0, false) * 100 -
              static_cast<int>(std::min<size_t>(m, 10000));
  size_t i = 0;
  size_t j = 0;
  bool run = false;
  while (i < n && j < m) {
    const int skip = cell(i, j + 1, false);
    int take = NONE;
    if (same(i, j) && cell(i + 1, j + 1, true) != NONE)
      take = (run ? 12 : 1) + bonus(j) + cell(i + 1, j + 1, true);
    if (take != NONE && take >= skip) {
      if (!out.ranges.empty() && out.ranges.back().end == held[j].begin)
        out.ranges.back().end = held[j].end;
      else
        out.ranges.push_back({held[j].begin, held[j].end});
      ++i;
      run = true;
    } else {
      run = false;
    }
    ++j;
  }
  if (i != n) return std::nullopt;
  return out;
}

} // namespace afterhours::fuzzy

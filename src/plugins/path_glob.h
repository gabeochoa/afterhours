#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

namespace afterhours {

namespace path_glob_detail {
// One path segment: * ? [abc] [a-z] [!a]. A malformed class is a literal [.
inline bool segment_matches(std::string_view pat, std::string_view text) {
  std::vector<std::vector<char>> memo(pat.size() + 1,
                                      std::vector<char>(text.size() + 1, -1));
  auto go = [&](auto &&self, size_t p, size_t t) -> bool {
    char &seen = memo[p][t];
    if (seen >= 0) return seen;
    bool result = false;
    if (p == pat.size()) {
      result = t == text.size();
    } else if (pat[p] == '*') {
      result = self(self, p + 1, t) || (t < text.size() && self(self, p, t + 1));
    } else if (t < text.size() && pat[p] == '?') {
      result = self(self, p + 1, t + 1);
    } else if (t < text.size() && pat[p] == '[') {
      size_t i = p + 1;
      const bool negated = i < pat.size() && (pat[i] == '!' || pat[i] == '^');
      if (negated) ++i;
      bool hit = false, closed = false, first = true;
      for (; i < pat.size(); ++i, first = false) {
        if (pat[i] == ']' && !first) { closed = true; break; }
        if (i + 2 < pat.size() && pat[i + 1] == '-' && pat[i + 2] != ']') {
          hit = hit || (text[t] >= pat[i] && text[t] <= pat[i + 2]);
          i += 2;
        } else {
          hit = hit || text[t] == pat[i];
        }
      }
      result = closed ? (hit != negated && self(self, i + 1, t + 1))
                      : (text[t] == '[' && self(self, p + 1, t + 1));
    } else if (t < text.size()) {
      result = pat[p] == text[t] && self(self, p + 1, t + 1);
    }
    seen = result;
    return result;
  };
  return go(go, 0, 0);
}
inline std::vector<std::string_view> segments(std::string_view value) {
  std::vector<std::string_view> out;
  while (true) {
    const size_t slash = value.find('/');
    out.push_back(value.substr(0, slash));
    if (slash == std::string_view::npos) return out;
    value.remove_prefix(slash + 1);
  }
}
} // namespace path_glob_detail

// ** crosses directories (including none); * and ? stay inside a segment.
// Separators are '/', and matching is byte-wise and case-sensitive, unlike
// the fnmatch this replaces, so Windows gets the same answers.
inline bool path_glob_matches(std::string_view pattern, std::string_view path) {
  const auto patterns = path_glob_detail::segments(pattern);
  const auto parts = path_glob_detail::segments(path);
  std::vector<std::vector<bool>> match(patterns.size() + 1,
                                       std::vector<bool>(parts.size() + 1));
  match[0][0] = true;
  for (size_t i = 0; i < patterns.size(); ++i)
    for (size_t j = 0; j <= parts.size(); ++j) {
      if (!match[i][j]) continue;
      if (patterns[i] == "**") {
        match[i + 1][j] = true;
        if (j < parts.size()) match[i][j + 1] = true;
      } else if (j < parts.size() &&
                 path_glob_detail::segment_matches(patterns[i], parts[j]))
        match[i + 1][j + 1] = true;
    }
  return match.back().back();
}

} // namespace afterhours

#pragma once

// Desktop GLSL 330/410 into ES 300, for raylib-style shaders. What ES
// cannot do is named in problems and left in place, so the compiler
// points at the real line. Not a GLSL compiler: implicit int-to-float
// and other desktop habits stay the game's to fix.

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace afterhours::glsl {

enum struct Stage { Vertex, Fragment };

struct Transformed {
  std::string source;
  bool changed = false;
  std::vector<std::string> problems;
};

namespace detail {
inline bool ident(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// End of the comment at i (newline excluded), or i if there is none.
inline std::size_t comment_end(std::string_view in, std::size_t i) {
  if (in.substr(i, 2) == "//") {
    const auto end = in.find('\n', i);
    return end == std::string_view::npos ? in.size() : end;
  }
  if (in.substr(i, 2) == "/*") {
    const auto end = in.find("*/", i + 2);
    return end == std::string_view::npos ? in.size() : end + 2;
  }
  return i;
}

// Identifiers outside comments; comments pass through byte for byte.
template <typename Fn> std::string map_tokens(std::string_view in, Fn fn) {
  std::string out;
  out.reserve(in.size());
  for (std::size_t i = 0; i < in.size();) {
    if (const auto stop = comment_end(in, i); stop != i) {
      out += in.substr(i, stop - i);
      i = stop;
    } else if (std::isalpha(static_cast<unsigned char>(in[i])) || in[i] == '_') {
      std::size_t j = i;
      while (j < in.size() && ident(in[j])) ++j;
      out += fn(in.substr(i, j - i));
      i = j;
    } else {
      out += in[i++];
    }
  }
  return out;
}

inline std::string_view trim(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
    s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
    s.remove_suffix(1);
  return s;
}
} // namespace detail

inline Transformed to_es300(std::string_view source, Stage stage) {
  Transformed result{std::string(source), false, {}};
  // Leading blanks and comments forgiven; ES wants #version first.
  std::size_t at = 0;
  for (;;) {
    while (at < source.size() &&
           std::isspace(static_cast<unsigned char>(source[at])))
      ++at;
    const auto stop = detail::comment_end(source, at);
    if (stop == at) break;
    at = stop;
  }
  if (!source.substr(at).starts_with("#version")) return result;
  const auto line_end = source.find('\n', at);
  const std::string_view line = detail::trim(
      source.substr(at, (line_end == std::string_view::npos ? source.size()
                                                             : line_end) - at));
  if (line.find(" es") != std::string_view::npos ||
      line == "#version 100")
    return result;
  int version = 0;
  {
    std::string_view rest = detail::trim(line.substr(8));
    for (const char c : rest) {
      if (!std::isdigit(static_cast<unsigned char>(c))) break;
      version = version * 10 + (c - '0');
    }
  }
  if (version != 330 && version != 410) {
    result.problems.push_back("GLSL " + std::to_string(version) +
                              " is outside the 330/410 subset this rewrites");
    return result;
  }

  std::string_view body = line_end == std::string_view::npos
                              ? std::string_view{}
                              : source.substr(line_end + 1);
  bool has_precision = false;
  std::string kept;
  for (std::size_t i = 0; i < body.size();) {
    const auto end = body.find('\n', i);
    const auto stop = end == std::string_view::npos ? body.size() : end + 1;
    const std::string_view raw = body.substr(i, stop - i);
    const std::string_view text = detail::trim(raw);
    if (text.starts_with("#extension")) {
      result.problems.push_back("dropped " + std::string(text));
    } else {
      if (text.starts_with("precision ")) has_precision = true;
      kept += raw;
    }
    i = stop;
  }

  std::vector<std::string> unsupported;
  const std::string mapped = detail::map_tokens(kept, [&](std::string_view token) {
    if (token == "noperspective" || token == "precise") return std::string{};
    if (token == "texture2D" || token == "texture2DProj")
      return std::string("texture");
    if (token == "double" || token == "dvec2" || token == "dvec3" ||
        token == "dvec4" || token == "dmat4" || token == "gl_ClipDistance" ||
        token == "image2D" || token == "subroutine" || token == "buffer") {
      const std::string name(token);
      if (std::find(unsupported.begin(), unsupported.end(), name) ==
          unsupported.end())
        unsupported.push_back(name);
    }
    return std::string(token);
  });
  for (const auto &name : unsupported)
    result.problems.push_back(name + " has no GLSL ES 300 spelling");

  result.source = "#version 300 es\n";
  if (!has_precision) {
    result.source += "precision highp float;\nprecision highp int;\n";
    if (stage == Stage::Fragment)
      result.source += "precision highp sampler2D;\n";
  }
  result.source += mapped;
  result.changed = true;
  return result;
}

} // namespace afterhours::glsl

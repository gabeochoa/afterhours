#pragma once

// Desktop GLSL 330/410 into GLSL ES 300, for the shaders a game already
// has. Every web port wrote this as ifdefs around each shader, or a string
// replace that also rewrote the word noperspective inside a comment.
//
// The subset is the shaders raylib games write: in/out, uniforms, texture(),
// layout locations, one fragment output. It changes the version line, adds
// the precision ES requires, and drops the interpolation and precision
// qualifiers ES has no spelling for. Things ES 300 cannot do at all are
// named in `problems` and left in the source, so the compile error points
// at the real line instead of at a silent rewrite. This is not a GLSL
// compiler and does not fix desktop habits ES rejects, like implicit
// int-to-float conversion.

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

// Calls fn(token) for identifiers outside comments, rebuilding the source
// from what fn returns. Comments pass through byte for byte.
template <typename Fn> std::string map_tokens(std::string_view in, Fn fn) {
  std::string out;
  out.reserve(in.size());
  for (std::size_t i = 0; i < in.size();) {
    if (in.substr(i, 2) == "//") {
      const auto end = in.find('\n', i);
      out += in.substr(i, (end == std::string_view::npos ? in.size() : end) - i);
      i = end == std::string_view::npos ? in.size() : end;
    } else if (in.substr(i, 2) == "/*") {
      const auto end = in.find("*/", i + 2);
      const auto stop = end == std::string_view::npos ? in.size() : end + 2;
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
  // The version directive has to be first in ES, and desktop shaders that
  // compile already put it there. Leading blank lines are the one liberty
  // taken, because a raw string literal often starts with one.
  std::size_t at = 0;
  for (;;) {
    while (at < source.size() &&
           std::isspace(static_cast<unsigned char>(source[at])))
      ++at;
    if (source.substr(at, 2) == "//") {
      const auto end = source.find('\n', at);
      at = end == std::string_view::npos ? source.size() : end + 1;
    } else if (source.substr(at, 2) == "/*") {
      const auto end = source.find("*/", at + 2);
      at = end == std::string_view::npos ? source.size() : end + 2;
    } else {
      break;
    }
  }
  if (!source.substr(at).starts_with("#version")) return result;
  const auto line_end = source.find('\n', at);
  const std::string_view line = detail::trim(
      source.substr(at, (line_end == std::string_view::npos ? source.size()
                                                             : line_end) - at));
  if (line.find(" es") != std::string_view::npos ||
      line == "#version 100")
    return result; // already ES: not ours to touch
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
  std::vector<std::string> dropped_extensions;
  std::string kept;
  for (std::size_t i = 0; i < body.size();) {
    const auto end = body.find('\n', i);
    const auto stop = end == std::string_view::npos ? body.size() : end + 1;
    const std::string_view raw = body.substr(i, stop - i);
    const std::string_view text = detail::trim(raw);
    if (text.starts_with("#extension")) {
      // Desktop extension names do not exist in ES. Dropping the line is
      // right for the common ones (the feature is core or absent) and the
      // problem list says which went.
      dropped_extensions.emplace_back(text);
    } else {
      if (text.starts_with("precision ")) has_precision = true;
      kept += raw;
    }
    i = stop;
  }
  for (const auto &extension : dropped_extensions)
    result.problems.push_back("dropped " + extension);

  std::vector<std::string> unsupported;
  const std::string mapped = detail::map_tokens(kept, [&](std::string_view token) {
    if (token == "noperspective" || token == "precise") return std::string{};
    if (token == "texture2D" || token == "texture2DProj")
      return std::string("texture");
    if (token == "double" || token == "dvec2" || token == "dvec3" ||
        token == "dvec4" || token == "dmat4" || token == "gl_ClipDistance" ||
        token == "image2D" || token == "subroutine" || token == "buffer") {
      const std::string name(token);
      bool seen = false;
      for (const auto &u : unsupported) seen |= u == name;
      if (!seen) unsupported.push_back(name);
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

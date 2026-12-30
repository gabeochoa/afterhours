#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ui_core_components.h"

namespace afterhours {
namespace ui {

// Inline objects: "[model:watermelon]" and "[icon:coin]" inside a sentence.
//
// The token lives in the string rather than beside it, which is what makes
// translations work. A translator gets "Click the [model:watermelon] to go
// home" and moves the token wherever their grammar wants it; the parser runs
// after the lookup and after fmt, so it sees the final sentence. Nothing
// here knows about models either. Layout needs a box and the renderers need
// a texture, so models.h registers a provider that renders one and this
// file stays about text.
//
// Providers paint in update_inline_objects(), before the UI pass, because
// rendering a model means opening a render target and that can't happen
// inside somebody else's.

struct InlineTexture {
  TextureType texture{};
  RectangleType source{}; // negative height flips, as raylib targets need
};

struct InlineObjectEntry {
  float width_em = 1.f;
  std::string alt;
  // Refresh whatever texture() will hand back. Called once a frame, outside
  // the UI render pass.
  std::function<void()> update;
  std::function<std::optional<InlineTexture>()> texture;
};

inline std::map<std::string, InlineObjectEntry> &inline_object_registry() {
  static std::map<std::string, InlineObjectEntry> entries;
  return entries;
}

inline void register_inline_object(std::string key, InlineObjectEntry entry) {
  inline_object_registry()[std::move(key)] = std::move(entry);
}

inline void register_inline_texture(std::string key, TextureType texture,
                                    float width_em = 1.f,
                                    std::string alt = {}) {
  register_inline_object(
      std::move(key),
      InlineObjectEntry{width_em, std::move(alt), {}, [texture] {
                          return InlineTexture{
                              texture,
                              {0.f, 0.f, static_cast<float>(texture.width),
                               static_cast<float>(texture.height)}};
                        }});
}

inline const InlineObjectEntry *find_inline_object(const std::string &key) {
  const auto it = inline_object_registry().find(key);
  return it == inline_object_registry().end() ? nullptr : &it->second;
}

inline void update_inline_objects() {
  for (auto &[key, entry] : inline_object_registry())
    if (entry.update)
      entry.update();
}

inline std::optional<InlineTexture>
inline_object_texture(const InlineObject &object) {
  const auto *entry = find_inline_object(object.key);
  return entry && entry->texture ? entry->texture() : std::nullopt;
}

// Tokens a string carries, in order. Translation validation compares these
// between the source and each locale, so a dropped or renamed watermelon
// fails a test instead of shipping as brackets.
inline std::vector<std::string> inline_tokens(std::string_view text) {
  std::vector<std::string> out;
  for (size_t i = 0; i < text.size();) {
    if (text.substr(i, 2) == "[[") { // escaped bracket
      i += 2;
      continue;
    }
    if (text[i] != '[') {
      i++;
      continue;
    }
    const size_t close = text.find(']', i);
    const size_t colon = text.find(':', i);
    if (close == std::string_view::npos || colon == std::string_view::npos ||
        colon > close || colon == i + 1 || close == colon + 1) {
      i++;
      continue;
    }
    const std::string_view token = text.substr(i + 1, close - i - 1);
    if (token.find_first_of(" \t\n[") != std::string_view::npos) {
      i++;
      continue;
    }
    out.emplace_back(token);
    i = close + 1;
  }
  return out;
}

// Split a finished sentence into runs. An unknown token stays visible as
// its own text: a missing icon should look broken in a screenshot rather
// than leave a polite gap nobody notices. "[[" escapes a bracket.
inline std::vector<TextSpan> parse_inline_text(std::string_view text,
                                               Color color) {
  std::vector<TextSpan> out;
  std::string plain;
  const auto flush = [&] {
    if (!plain.empty()) {
      out.push_back(TextSpan{plain, color});
      plain.clear();
    }
  };
  for (size_t i = 0; i < text.size();) {
    if (text.substr(i, 2) == "[[") {
      plain += '[';
      i += 2;
      continue;
    }
    if (text[i] == '[') {
      const size_t close = text.find(']', i);
      if (close != std::string_view::npos) {
        const std::string key(text.substr(i + 1, close - i - 1));
        if (const auto *entry = find_inline_object(key)) {
          flush();
          TextSpan span{kInlineObjectText, color};
          span.object = InlineObject{key, entry->width_em,
                                     entry->alt.empty() ? key : entry->alt};
          out.push_back(std::move(span));
          i = close + 1;
          continue;
        }
      }
    }
    plain += text[i++];
  }
  flush();
  return out;
}

inline bool has_inline_objects(const std::vector<TextSpan> &spans) {
  for (const auto &s : spans)
    if (s.object)
      return true;
  return false;
}

// The sentence as somebody would read it aloud.
inline std::string inline_alt_text(const std::vector<TextSpan> &spans) {
  std::string out;
  for (const auto &s : spans)
    out += s.object ? s.object->alt : s.text;
  return out;
}

} // namespace ui
} // namespace afterhours

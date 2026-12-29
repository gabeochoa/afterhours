#pragma once

#include "ui_core_components.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace afterhours::ui {

// [BOLD] [/BOLD] [COLOR:name] [/COLOR] [RESET] into the TextSpan runs the
// renderer already draws. Color names belong to the game, so the resolver
// maps them; an unknown name keeps the current color. Unknown brackets
// stay literal (Chef's parser ate them), [[ is a literal [, and [ITALIC]
// is recognized and dropped because TextSpan has no italic face yet.
inline std::vector<TextSpan> parse_styled_text(
    std::string_view text, Color default_color,
    const std::function<std::optional<Color>(std::string_view)> &resolve_color = {}) {
  std::vector<TextSpan> runs;
  std::vector<Color> colors{default_color};
  int bold = 0;
  int italic = 0;
  std::string current;
  auto flush = [&] {
    if (current.empty()) return;
    TextSpan run{current, colors.back(),
                 bold > 0 ? colors::FontWeight::Bold
                          : colors::FontWeight::Regular};
    run.italic = italic > 0;
    runs.push_back(std::move(run));
    current.clear();
  };
  for (size_t at = 0; at < text.size();) {
    if (text[at] != '[') { current += text[at++]; continue; }
    if (text.substr(at, 2) == "[[") { current += '['; at += 2; continue; }
    const size_t close = text.find(']', at);
    if (close == std::string_view::npos) {
      current += text.substr(at);
      break;
    }
    const std::string_view marker = text.substr(at + 1, close - at - 1);
    bool known = true;
    if (marker == "BOLD") { flush(); ++bold; }
    else if (marker == "/BOLD") { flush(); bold = bold > 0 ? bold - 1 : 0; }
    else if (marker == "ITALIC") { flush(); ++italic; }
    else if (marker == "/ITALIC") { flush(); italic = italic > 0 ? italic - 1 : 0; }
    else if (marker == "RESET") { flush(); colors = {default_color}; bold = 0; italic = 0; }
    else if (marker == "/COLOR") {
      flush();
      if (colors.size() > 1) colors.pop_back();
    } else if (marker.starts_with("COLOR:") && marker.size() > 6) {
      flush();
      const auto resolved =
          resolve_color ? resolve_color(marker.substr(6)) : std::nullopt;
      colors.push_back(resolved.value_or(colors.back()));
    } else {
      known = false;
    }
    if (known) at = close + 1;
    else { current += text[at++]; }
  }
  flush();
  return runs;
}

inline std::string strip_styled_markup(std::string_view text) {
  std::string out;
  for (const TextSpan &run : parse_styled_text(text, Color{}))
    out += run.text;
  return out;
}

} // namespace afterhours::ui

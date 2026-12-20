#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afterhours::markdown {

// Blocks and inline spans, and nothing about how they look. There's no colour,
// font, width or bullet glyph in here, because two apps already disagree about
// all of that and neither disagreement belongs in a parser.
//
// The donor's scope is the scope: headings, paragraphs, bullet items, fenced
// code, images, tables and blanks, one block per source line. Quotes, ordered
// lists, horizontal rules and nested emphasis aren't in it, so they come back
// as paragraph text rather than as a guess.

enum class Kind { Heading, Paragraph, ListItem, Code, Image, Table, Blank };

inline bool literal(Kind kind) {
  return kind == Kind::Code || kind == Kind::Table;
}

enum class Style { Link, Bold, Italic, Code };

struct Span {
  size_t begin = 0; // bytes of the block's visible text
  size_t end = 0;
  Style style = Style::Link;
  std::string target; // links and images only
};

struct Block {
  Kind kind = Kind::Paragraph;
  std::string text; // markers removed, except code and table rows
  int level = 0;    // heading depth; 1 marks a table's header rule
  int source_line = 1;
  int source_column = 1;
  std::vector<Span> spans;
  std::vector<std::string> cells; // table rows, inline markers removed
  std::string language;           // a fence's tag, on every line it covers
};

namespace detail {

inline std::string_view trimmed(std::string_view input) {
  const auto space = [](char c) {
    return std::isspace(static_cast<unsigned char>(c)) != 0;
  };
  while (!input.empty() && space(input.front()))
    input.remove_prefix(1);
  while (!input.empty() && space(input.back()))
    input.remove_suffix(1);
  return input;
}

inline std::string link_target(std::string_view text, size_t open, size_t end) {
  const std::string_view target = trimmed(text.substr(open, end - open));
  return std::string(target.substr(0, target.find(' ')));
}

inline int column_at_byte(std::string_view text, size_t byte) {
  int column = 1;
  for (size_t i = 0; i < std::min(byte, text.size()); ++i)
    if ((static_cast<unsigned char>(text[i]) & 0xc0) != 0x80)
      ++column;
  return column;
}

} // namespace detail

inline bool is_markdown_path(std::string_view path) {
  std::string ext = std::filesystem::path(path).extension().string();
  for (char &c : ext)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return ext == ".md" || ext == ".markdown";
}

// Visible text with the markers removed, plus the spans they described.
// Unclosed code or emphasis stays literal, and an underscore inside a word
// is a snake_case identifier rather than italics.
inline std::string inline_spans(std::string_view text, std::vector<Span> &spans,
                                size_t offset = 0) {
  std::string out;
  const auto word = [&](size_t at) {
    return at < text.size() &&
           std::isalnum(static_cast<unsigned char>(text[at])) != 0;
  };
  const auto styled = [&](std::string_view content, Style style,
                          std::string target = {}) {
    const size_t begin = out.size();
    out += content;
    spans.push_back(
        {offset + begin, offset + out.size(), style, std::move(target)});
  };
  for (size_t i = 0; i < text.size();) {
    const char c = text[i];
    if (c == '\\' && i + 1 < text.size() &&
        std::ispunct(static_cast<unsigned char>(text[i + 1]))) {
      out += text[i + 1];
      i += 2;
      continue;
    }
    if (c == '`') {
      const size_t close = text.find('`', i + 1);
      if (close != std::string_view::npos && close > i + 1) {
        styled(text.substr(i + 1, close - i - 1), Style::Code);
        i = close + 1;
        continue;
      }
    } else if (c == '[' && (i == 0 || text[i - 1] != '!')) {
      const size_t close = text.find("](", i + 1);
      const size_t end =
          close == std::string_view::npos ? close : text.find(')', close + 2);
      if (end != std::string_view::npos &&
          text.substr(i + 1, close - i - 1).find('[') ==
              std::string_view::npos) {
        std::string target = detail::link_target(text, close + 2, end);
        const std::string_view label = text.substr(i + 1, close - i - 1);
        // Every target survives, web ones included. Whether to open it is the
        // app's decision, and the donor dropping it here made that call early.
        if (target.empty())
          out += label;
        else
          styled(label, Style::Link, std::move(target));
        i = end + 1;
        continue;
      }
    } else if (c == '*' || c == '_') {
      const bool strong = i + 1 < text.size() && text[i + 1] == c;
      const std::string_view marker = text.substr(i, strong ? 2 : 1);
      const size_t from = i + marker.size();
      if (from < text.size() &&
          !std::isspace(static_cast<unsigned char>(text[from])) &&
          (c == '*' || i == 0 || !word(i - 1))) {
        size_t close = text.find(marker, from + 1);
        while (close != std::string_view::npos &&
               (std::isspace(static_cast<unsigned char>(text[close - 1])) ||
                (c == '_' && word(close + marker.size())) ||
                (!strong && close + 1 < text.size() && text[close + 1] == c)))
          close = text.find(marker, close + (strong ? 1 : 2));
        if (close != std::string_view::npos) {
          styled(text.substr(from, close - from),
                 strong ? Style::Bold : Style::Italic);
          i = close + marker.size();
          continue;
        }
      }
    }
    out += c;
    ++i;
  }
  return out;
}

// GitHub's heading anchor: lowercase, spaces to '-', punctuation dropped.
inline std::string slug(std::string_view heading) {
  std::string out;
  for (const unsigned char c : heading) {
    if (std::isalnum(c) || c >= 128 || c == '-' || c == '_')
      out += static_cast<char>(std::tolower(c));
    else if (c == ' ')
      out += '-';
  }
  return out;
}

namespace detail {

inline Block image_block(std::string_view line) {
  const size_t close = line.find("](");
  const size_t end =
      close == std::string_view::npos ? close : line.find(')', close + 2);
  Block block;
  block.kind = Kind::Image;
  block.text = close != std::string_view::npos && close > 2
                   ? std::string(line.substr(2, close - 2))
                   : "image";
  const std::string target =
      end == std::string_view::npos ? std::string{}
                                    : link_target(line, close + 2, end);
  if (!target.empty())
    block.spans.push_back({0, block.text.size(), Style::Link, target});
  return block;
}

inline std::vector<std::string> table_cells(std::string_view row) {
  if (row.starts_with('|'))
    row.remove_prefix(1);
  if (row.ends_with('|'))
    row.remove_suffix(1);
  std::vector<std::string> cells;
  for (size_t begin = 0;;) {
    size_t end = row.find('|', begin);
    while (end != std::string_view::npos && end > 0 && row[end - 1] == '\\')
      end = row.find('|', end + 1);
    std::vector<Span> ignored;
    cells.push_back(inline_spans(
        trimmed(row.substr(begin, end == std::string_view::npos
                                      ? end
                                      : end - begin)),
        ignored));
    if (end == std::string_view::npos)
      return cells;
    begin = end + 1;
  }
}

} // namespace detail

inline std::vector<Block> parse(std::string_view text) {
  std::vector<Block> blocks;
  bool in_code = false;
  std::string language;
  int source_line = 1;
  for (size_t start = 0; start < text.size(); ++source_line) {
    size_t end = text.find('\n', start);
    const bool last = end == std::string_view::npos;
    if (last)
      end = text.size();
    std::string_view line = text.substr(start, end - start);
    start = last ? text.size() : end + 1;
    if (line.ends_with('\r'))
      line.remove_suffix(1);
    const std::string_view stripped = detail::trimmed(line);
    const size_t count = blocks.size();

    if (stripped.starts_with("```")) {
      in_code = !in_code;
      const std::string_view tag = detail::trimmed(stripped.substr(3));
      language = in_code ? std::string(tag.substr(0, tag.find(' ')))
                         : std::string{};
    } else if (in_code) {
      blocks.push_back({Kind::Code, std::string(line), 0, 1, 1, {}, {}, language});
    } else if (stripped.empty()) {
      blocks.push_back({Kind::Blank, "", 0});
    } else if (stripped.starts_with("![")) {
      blocks.push_back(detail::image_block(stripped));
    } else if (stripped.starts_with('#')) {
      size_t hashes = 0;
      while (hashes < stripped.size() && stripped[hashes] == '#')
        ++hashes;
      std::vector<Span> spans;
      if (hashes <= 6 && hashes < stripped.size() && stripped[hashes] == ' ') {
        std::string body =
            inline_spans(detail::trimmed(stripped.substr(hashes + 1)), spans);
        blocks.push_back({Kind::Heading, std::move(body),
                          static_cast<int>(hashes), 1, 1, std::move(spans)});
      } else {
        blocks.push_back({Kind::Paragraph, inline_spans(stripped, spans), 0, 1,
                          1, std::move(spans)});
      }
    } else if (stripped.starts_with('|')) {
      std::vector<std::string> cells = detail::table_cells(stripped);
      const bool rule = std::all_of(
          cells.begin(), cells.end(), [](const std::string &cell) {
            return cell.find('-') != std::string::npos &&
                   cell.find_first_not_of("-: ") == std::string::npos;
          });
      blocks.push_back({Kind::Table, std::string(stripped), rule ? 1 : 0, 1, 1,
                        {}, std::move(cells)});
    } else if (stripped.starts_with("- ") || stripped.starts_with("* ")) {
      std::vector<Span> spans;
      // No bullet in the text: which glyph a list gets is the app's business.
      blocks.push_back({Kind::ListItem,
                        inline_spans(stripped.substr(2), spans), 0, 1, 1,
                        std::move(spans)});
    } else {
      std::vector<Span> spans;
      blocks.push_back({Kind::Paragraph, inline_spans(stripped, spans), 0, 1, 1,
                        std::move(spans)});
    }

    if (blocks.size() != count) {
      Block &block = blocks.back();
      block.source_line = source_line;
      const size_t begin = line.find(block.kind == Kind::ListItem ||
                                             block.kind == Kind::Table
                                         ? stripped
                                         : std::string_view(block.text));
      block.source_column =
          begin == std::string_view::npos
              ? 1
              : detail::column_at_byte(line, begin);
    }
  }
  return blocks;
}

} // namespace afterhours::markdown

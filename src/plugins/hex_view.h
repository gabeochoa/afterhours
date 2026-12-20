#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afterhours::hex_view {

struct Preview {
  std::vector<std::string> lines;
  size_t shown = 0;
  size_t loaded = 0;
  bool truncated = false;
};

inline std::pair<size_t, size_t> visible_rows(size_t count, float offset,
                                              float height, float row_height) {
  if (count == 0 || row_height <= 0.f) return {0, 0};
  auto first = static_cast<size_t>(std::max(0.f, std::floor(offset / row_height) - 2.f));
  auto last = static_cast<size_t>(std::max(0.f, std::ceil((offset + height) / row_height) + 2.f));
  return {std::min(first, count), std::min(last, count)};
}

inline Preview make(std::string_view bytes, size_t offset = 0,
                    size_t limit = 4096, size_t address_base = 0) {
  Preview preview;
  preview.loaded = bytes.size();
  offset = std::min(offset, bytes.size());
  const size_t end = offset + std::min(bytes.size() - offset, limit);
  preview.shown = end - offset;
  preview.truncated = end < bytes.size();
  for (size_t base = offset; base < end; base += 16) {
    const size_t count = std::min<size_t>(16, end - base);
    std::string line = std::format("{:08x}  ", address_base + base);
    for (size_t i = 0; i < 16; ++i) {
      line += i < count
                  ? std::format("{:02x} ", static_cast<unsigned char>(bytes[base + i]))
                  : "   ";
      if (i == 7) line += " ";
    }
    line += " |";
    for (size_t i = 0; i < count; ++i) {
      const unsigned char c = static_cast<unsigned char>(bytes[base + i]);
      line += c >= 0x20 && c < 0x7F ? static_cast<char>(c) : '.';
    }
    preview.lines.push_back(line + "|");
  }
  return preview;
}

inline std::string summary(const Preview &preview) {
  return std::format("Hex preview: {} of {} loaded bytes{}", preview.shown,
                     preview.loaded, preview.truncated ? " (truncated)" : "");
}

} // namespace afterhours::hex_view

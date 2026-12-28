#pragma once


#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "font_coverage.h"

namespace afterhours::glyph_audit {

struct Missing {
  uint32_t codepoint = 0;
  size_t count = 0;
  std::string first_file;
  size_t first_line = 0;
};

struct Report {
  std::vector<Missing> missing; // by codepoint
  size_t files_scanned = 0;
  size_t files_skipped = 0; // binary/unreadable
  size_t codepoints_seen = 0;
  [[nodiscard]] bool clean() const { return missing.empty(); }
};

inline bool needs_glyph(uint32_t cp) {
  return cp >= 0x20 && cp != 0x7F && !font_coverage::is_invisible_modifier(cp);
}

inline void audit_text(std::string_view text, const font_coverage::Ranges &covered,
                       std::map<uint32_t, Missing> &found, Report &report,
                       const std::string &name) {
  size_t line = 1;
  size_t i = 0;
  while (i < text.size()) {
    if (text[i] == '\n') {
      ++line;
      ++i;
      continue;
    }
    unsigned char buf[5] = {};
    for (size_t k = 0; k < 4 && i + k < text.size(); ++k)
      buf[k] = static_cast<unsigned char>(text[i + k]);
    size_t len = 0;
    const uint32_t cp = font_coverage::decode_utf8(buf, len);
    if (len == 0 || i + len > text.size()) {
      ++i;
      continue;
    }
    i += len;
    if (!needs_glyph(cp))
      continue;
    ++report.codepoints_seen;
    if (font_coverage::covers(covered, cp))
      continue;
    Missing &m = found[cp];
    if (m.count == 0) {
      m.codepoint = cp;
      m.first_file = name;
      m.first_line = line;
    }
    ++m.count;
  }
}

inline font_coverage::Ranges merge(std::vector<font_coverage::Ranges> faces) {
  font_coverage::Ranges all;
  for (auto &face : faces)
    all.insert(all.end(), face.begin(), face.end());
  return font_coverage::merge_ranges(std::move(all));
}

inline Report audit_paths(const std::vector<std::filesystem::path> &paths,
                          const font_coverage::Ranges &covered) {
  namespace fs = std::filesystem;
  Report report;
  std::map<uint32_t, Missing> found;
  const auto scan = [&](const fs::path &path) {
    std::vector<unsigned char> bytes;
    std::error_code ec;
    if (!font_coverage::read_file(path.string().c_str(), bytes) &&
        fs::file_size(path, ec) != 0) {
      ++report.files_skipped;
      return;
    }
    std::string text(bytes.begin(), bytes.end());
    if (text.substr(0, 4096).find('\0') != std::string::npos) {
      ++report.files_skipped;
      return;
    }
    ++report.files_scanned;
    audit_text(text, covered, found, report, path.string());
  };
  std::error_code ec;
  for (const fs::path &path : paths) {
    if (fs::is_directory(path, ec)) {
      std::vector<fs::path> files;
      for (const auto &entry : fs::recursive_directory_iterator(path, ec))
        if (entry.is_regular_file(ec))
          files.push_back(entry.path());
      std::sort(files.begin(), files.end());
      for (const fs::path &file : files)
        scan(file);
    } else {
      scan(path);
    }
  }
  for (auto &[cp, m] : found)
    report.missing.push_back(m);
  return report;
}

}

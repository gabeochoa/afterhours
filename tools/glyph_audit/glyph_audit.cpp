// glyph_audit --font a.ttf [--font b.ttf] <text file or dir>...
//
// Exits 1 when something's missing, so a locale check can fail a build
// instead of shipping boxes. Fonts come from the cmap through
// font_coverage.h, the same parser the renderer records coverage with.
#include <afterhours/src/glyph_audit.h>

#include <cstdio>
#include <string>
#include <vector>

int main(int argc, char **argv) {
  using namespace afterhours;
  std::vector<font_coverage::Ranges> faces;
  std::vector<std::filesystem::path> paths;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--font" && i + 1 < argc) {
      font_coverage::Ranges ranges;
      if (!font_coverage::parse_file(argv[++i], ranges)) {
        std::fprintf(stderr, "glyph_audit: can't read a cmap from %s\n", argv[i]);
        return 2;
      }
      faces.push_back(ranges);
    } else if (arg == "-h" || arg == "--help") {
      std::printf("usage: glyph_audit --font a.ttf [--font b.ttf] <file|dir>...\n");
      return 0;
    } else {
      paths.emplace_back(arg);
    }
  }
  if (faces.empty() || paths.empty()) {
    std::fprintf(stderr, "usage: glyph_audit --font a.ttf [--font b.ttf] <file|dir>...\n");
    return 2;
  }
  const auto report = glyph_audit::audit_paths(paths, glyph_audit::merge(faces));
  for (const auto &m : report.missing)
    std::printf("U+%04X  %zu use(s), first at %s:%zu\n", m.codepoint, m.count,
                m.first_file.c_str(), m.first_line);
  std::printf("%zu missing codepoint(s); %zu file(s) scanned, %zu skipped, "
              "%zu codepoints\n",
              report.missing.size(), report.files_scanned,
              report.files_skipped, report.codepoints_seen);
  return report.clean() ? 0 : 1;
}

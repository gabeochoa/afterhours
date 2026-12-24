// Binary atomic writes with a .bak and a read that falls back (plant G8),
// against real files in a temp directory. The payload carries a magic and
// a checksum of its own, because that's the shape a save has and it's
// what lets corruption be a thing the test can actually cause.
#include <afterhours/src/plugins/files.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <numeric>

namespace fs = std::filesystem;
using afterhours::files;
static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  run++;
  if (ok) passed++; else std::fprintf(stderr, "  FAIL: %s\n", what);
}

// "SV" + version + every byte value in turn + a checksum byte.
static std::vector<std::uint8_t> save(std::uint8_t version, int repeats = 4) {
  std::vector<std::uint8_t> out{'S', 'V', version};
  for (int r = 0; r < repeats; r++)
    for (int i = 0; i < 256; i++) out.push_back(static_cast<std::uint8_t>(i));
  out.push_back(static_cast<std::uint8_t>(
      std::accumulate(out.begin(), out.end(), 0)));
  return out;
}
static bool valid_save(std::span<const std::uint8_t> b) {
  return b.size() > 4 && b[0] == 'S' && b[1] == 'V' &&
         b.back() == static_cast<std::uint8_t>(
                         std::accumulate(b.begin(), b.end() - 1, 0));
}
static void scribble(const fs::path &path, const char *text) {
  std::ofstream out(path, std::ios::binary);
  out << text;
}

int main() {
  std::error_code ec;
  const fs::path dir = fs::temp_directory_path(ec) / "afh_binary_backup_test";
  fs::remove_all(dir, ec);
  const fs::path path = dir / "nested" / "save.bin";

  check(files::backup_path(path) == fs::path(path.string() + ".bak"),
        "the backup sits beside the save");
  check(files::write_bytes_atomic(path, save(1), true),
        "a first save writes, directories and all");
  check(!fs::exists(files::backup_path(path)),
        "and invents no backup for a file that wasn't there");
  auto got = files::read_with_backup(path, valid_save);
  check(got && !got->from_backup && got->bytes == save(1),
        "every byte survives, embedded NULs included");
  check(got && std::count(got->bytes.begin(), got->bytes.end(), 0) == 4,
        "the NULs are really in there");

  check(files::write_bytes_atomic(path, save(2), true), "second save");
  check(files::read_bytes(files::backup_path(path)) == save(1),
        "the backup holds the previous save, not the new one");
  check(files::write_bytes_atomic(path, save(3), true), "third save");
  check(files::read_bytes(files::backup_path(path)) == save(2),
        "rotation keeps exactly one generation back");

  // Corrupt the primary the way a torn write or a bad sector would.
  scribble(path, "SV\x03 truncated");
  got = files::read_with_backup(path, valid_save);
  check(got && got->from_backup && got->bytes == save(2),
        "a corrupt primary falls back, and says it did");
  check(files::read_with_backup(path).has_value() &&
            !files::read_with_backup(path)->from_backup,
        "without a validator, corrupt bytes are still bytes");

  fs::remove(path);
  got = files::read_with_backup(path, valid_save);
  check(got && got->from_backup && got->bytes == save(2),
        "a missing primary falls back too");
  scribble(files::backup_path(path), "also broken");
  check(!files::read_with_backup(path, valid_save),
        "both broken is nothing, not a guess");
  check(!files::read_with_backup(dir / "never.bin", valid_save),
        "neither file is nothing either");

  // keep_backup is opt-in, and an empty payload is a real payload.
  check(files::write_bytes_atomic(path, save(4), true), "save again");
  scribble(files::backup_path(path), "sentinel");
  check(files::write_bytes_atomic(path, save(5)), "unbacked save");
  check(files::read_string(files::backup_path(path)) == "sentinel",
        "an unbacked write doesn't touch the backup");
  check(files::write_bytes_atomic(dir / "empty.bin", {}, true), "empty writes");
  check(files::read_with_backup(dir / "empty.bin").has_value() &&
            files::read_with_backup(dir / "empty.bin")->bytes.empty(),
        "and reads back empty rather than missing");
  check(!files::write_bytes_atomic(dir, save(6), true),
        "a directory refuses");
  check(fs::is_directory(dir), "and stays a directory");

  int temps = 0;
  for (const auto &e : fs::recursive_directory_iterator(dir))
    if (e.path().string().ends_with(files::TEMP_SUFFIX)) temps++;
  check(temps == 0, "no temp files are left behind");
  std::printf("save: %zu bytes, %d temps left\n", save(1).size(), temps);
  fs::remove_all(dir, ec);
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

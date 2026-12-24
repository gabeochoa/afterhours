#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/plugins/save_envelope.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

using namespace afterhours::save_envelope;
namespace fs = std::filesystem;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)
static Bytes bytes_of(std::string s) { return {s.begin(), s.end()}; }
static std::string text_of(const Bytes &b) { return {b.begin(), b.end()}; }

int main() {
  Envelope saves(7);
  saves.migration(5, [](Contents c) -> std::optional<Contents> {
    // v5 worlds have no speed; the header gains nothing.
    auto payload = text_of(c.payload);
    if (!payload.starts_with("pos=")) return std::nullopt;
    c.payload = bytes_of(payload + ";speed=3");
    return c;
  });
  saves.migration(6, [](Contents c) -> std::optional<Contents> {
    c.payload = bytes_of(text_of(c.payload) + ";day=1");
    c.header = bytes_of(text_of(c.header) + " (migrated)");
    return c;
  });

  const Bytes header = bytes_of("Salty Fox, day 3");
  Bytes world = bytes_of("pos=1,2");
  world.push_back(0); // a blob is binary, nulls included
  const Bytes old = Envelope::encode_at(5, header, world);
  auto loaded = saves.decode(old);
  CHECK(loaded.status == Status::Migrated && loaded.found_version == 5);
  CHECK(text_of(loaded.contents.payload).starts_with("pos=1,2"));
  CHECK(text_of(loaded.contents.payload).ends_with(";speed=3;day=1"));
  CHECK(text_of(loaded.contents.header) == "Salty Fox, day 3 (migrated)");

  // Current saves round-trip byte for byte.
  const Bytes now = saves.encode(header, world);
  auto round = saves.decode(now);
  CHECK(round.status == Status::Ok && round.contents.payload == world &&
        round.contents.header == header);

  // The picker reads the header of a world it never decodes -- including a
  // file whose payload was torn off, which load then calls corrupt.
  const auto dir = fs::temp_directory_path() / "ah-save-envelope-test";
  fs::create_directories(dir);
  const auto path = dir / "slot1.sav";
  Bytes big(512 * 1024, 0x5a);
  CHECK(saves.save_file(path, header, big));
  auto row = saves.preview_file(path);
  CHECK(row.has_header() && text_of(row.header) == "Salty Fox, day 3");
  CHECK(row.payload_size == big.size());
  fs::resize_file(path, Envelope::kPrefix + header.size() + 10);
  CHECK(saves.preview_file(path).has_header());
  auto torn = saves.load_file(path);
  CHECK(torn.status == Status::Corrupt);
  printf("  torn: %s\n", torn.message.c_str());

  // Corrupt and too-new are different answers, and too-new still previews.
  Bytes flipped = now;
  flipped.back() ^= 1;
  CHECK(saves.decode(flipped).status == Status::Corrupt);
  Bytes header_flipped = now;
  header_flipped[Envelope::kPrefix] ^= 1;
  CHECK(saves.preview(header_flipped).status == Status::Corrupt);
  const Bytes future = Envelope::encode_at(9, header, world);
  CHECK(saves.preview(future).status == Status::TooNew);
  CHECK(saves.preview(future).has_header());
  CHECK(saves.decode(future).status == Status::TooNew);
  CHECK(saves.decode(future).contents.payload.empty());
  CHECK(saves.decode(bytes_of("hello")).status == Status::Corrupt);
  Bytes trailing = now;
  trailing.push_back(1);
  CHECK(saves.decode(trailing).status == Status::Corrupt);

  // A missing step and a rejected save are corrupt with a reason, and a
  // missing file is neither.
  Envelope gapped(7);
  CHECK(gapped.decode(old).status == Status::Corrupt);
  printf("  gapped: %s\n", gapped.decode(old).message.c_str());
  CHECK(saves.decode(Envelope::encode_at(5, header, bytes_of("junk")))
            .status == Status::Corrupt);
  CHECK(saves.load_file(dir / "absent.sav").status == Status::Missing);
  CHECK(saves.preview_file(dir / "absent.sav").status == Status::Missing);

  // Another game's save, and a payload past the input boundary.
  Envelope mine(7, "pharmasea"), theirs(7, "kart");
  const Bytes kart_save = theirs.encode(header, world);
  CHECK(mine.decode(kart_save).status == Status::Corrupt);
  printf("  wrong game: %s\n", mine.decode(kart_save).message.c_str());
  CHECK(theirs.decode(kart_save).ok());
  Envelope tiny(7);
  tiny.max_payload = 4;
  CHECK(tiny.preview(now).status == Status::Corrupt);

  // Empty header and payload are a save too.
  CHECK(saves.decode(saves.encode({}, {})).ok());

  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

#include <afterhours/src/plugins/save_slots.h>

#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace afterhours::saves;
using afterhours::files;

namespace {
int failures = 0;
void check(bool ok, const std::string &what) {
  if (!ok) {
    failures++;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
  }
}
SaveHeader header_for(int generation) {
  SaveHeader header;
  header.display_name = "Map " + std::to_string(generation);
  header.summary = "3 labels, ink drawn";
  header.written_at = 1797724200 + generation;
  header.playtime_seconds = 3600 + generation;
  header.numbers = {{"day", generation}, {"coins", 100 * generation},
                    {"stars", 3}};
  header.thumbnail = std::string("\x89PNG-thumb-", 11) +
                     std::to_string(generation);
  return header;
}
std::string payload_for(int generation) {
  return "world-generation-" + std::to_string(generation) +
         std::string("\0\1\2", 3);
}
bool coherent(const std::optional<LoadedSave> &loaded, int generation) {
  return loaded && loaded->header.display_name ==
                       "Map " + std::to_string(generation) &&
         loaded->header.thumbnail == header_for(generation).thumbnail &&
         loaded->payload == payload_for(generation);
}
void overwrite(const fs::path &path, const std::string &bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << bytes;
}
std::string slurp(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
} // namespace

int main() {
  std::error_code ec;
  const fs::path root = fs::temp_directory_path(ec) /
                        ("afh_save_slots_test_" + std::to_string(getpid()));
  fs::remove_all(root, ec);

  {
    SaveSlots slots(root / "manual", 8, 3);
    check(slots.list_slots().size() == 8 &&
              slots.list_slots()[0].state == SlotState::Empty,
          "a fresh catalogue has eight empty slots");
    check(!slots.write_slot(0, header_for(1), "x") &&
              !slots.write_slot(9, header_for(1), "x") && !slots.load_slot(9),
          "slots are 1-based and bounded");
    check(slots.write_slot(2, header_for(1), payload_for(1)), "write slot");
    check(coherent(slots.load_slot(2), 1), "slot round-trips");
    const auto listed = slots.list_slots();
    check(listed[1].state == SlotState::Present && listed[1].header &&
              listed[1].header->numbers.at("day") == 1 &&
              listed[1].header->playtime_seconds == 3601,
          "the catalogue carries preview numbers");

    // Corrupt the payload beyond recognition. Listing must still work,
    // which it can only do by not reading that file.
    overwrite(root / "manual" / "slot_02.payload", std::string("garbage\0\0\0", 10));
    const auto still = slots.list_slots();
    check(still[1].state == SlotState::Present && still[1].header &&
              still[1].header->thumbnail == header_for(1).thumbnail,
          "a corrupt payload with a good header still lists, thumbnail and all");
    check(!slots.load_slot(2), "loading refuses the corrupt payload");

    check(slots.write_slot(2, header_for(2), payload_for(2)) &&
              coherent(slots.load_slot(2), 2),
          "overwriting a corrupt slot heals it");
    SaveHeader huge = header_for(3);
    huge.thumbnail.assign(5u << 20, 'x');
    check(!slots.write_slot(2, huge, payload_for(3)) &&
              coherent(slots.load_slot(2), 2),
          "an oversized thumbnail refuses before touching the pair");
    overwrite(root / "manual" / "slot_02.payload",
              payload_for(2).substr(0, 5));
    check(!slots.load_slot(2), "a truncated payload is refused");
    check(slots.write_slot(2, header_for(2), payload_for(2)), "rewrite");

    std::string broken = slurp(root / "manual" / "slot_02.header");
    broken[broken.size() / 2] ^= 1;
    overwrite(root / "manual" / "slot_02.header", broken);
    check(slots.list_slots()[1].state == SlotState::Corrupt &&
              !slots.load_slot(2),
          "a flipped header byte reads as corrupt, not as a save");
    fs::remove(root / "manual" / "slot_02.payload", ec);
    check(slots.list_slots()[1].state == SlotState::Corrupt,
          "a lone header is a broken pair");
    check(slots.delete_slot(2) &&
              slots.list_slots()[1].state == SlotState::Empty &&
              slots.delete_slot(2),
          "delete clears the pair and tolerates an empty slot");

    overwrite(root / "manual" / "slot_03.afh-journal", "not a journal");
    check(slots.list_slots()[2].state == SlotState::Corrupt &&
              !slots.write_slot(3, header_for(1), payload_for(1)) &&
              slurp(root / "manual" / "slot_03.afh-journal") == "not a journal",
          "a damaged journal blocks the slot and stays as evidence");
  }

  {
    SaveSlots slots(root / "auto", 8, 3);
    for (int generation = 1; generation <= 5; generation++)
      check(slots.write_autosave(header_for(generation),
                                 payload_for(generation)),
            "autosave " + std::to_string(generation));
    const auto listed = slots.list_autosaves();
    check(listed.size() == 3 && listed[0].sequence == 5 &&
              listed[1].sequence == 4 && listed[2].sequence == 3,
          "rotation keeps the newest three, newest first");
    check(coherent(slots.load_latest_autosave(), 5), "latest autosave");
    overwrite(root / "auto" / "autosave_000005.payload", "torn");
    check(slots.list_autosaves()[0].state == SlotState::Present,
          "the torn newest autosave still lists from its header");
    check(coherent(slots.load_latest_autosave(), 4),
          "a corrupt newest autosave falls back to the previous pair");
    std::string broken = slurp(root / "auto" / "autosave_000004.header");
    broken[40] ^= 1;
    overwrite(root / "auto" / "autosave_000004.header", broken);
    check(slots.list_autosaves()[1].state == SlotState::Corrupt &&
              coherent(slots.load_latest_autosave(), 3),
          "a corrupt header falls back too");
    check(slots.write_autosave(header_for(6), payload_for(6)) &&
              slots.list_autosaves()[0].sequence == 6 &&
              coherent(slots.load_latest_autosave(), 6),
          "a corrupt header held its sequence instead of being reused");
  }

  // Kill a child at every journal boundary of a second autosave in the
  // rotation, then reload in the parent. Before the journal commits the
  // previous pair must load; from the commit on, recovery finishes the new
  // pair. Either way the header and payload belong to one generation.
  using Stage = files::FileGroupStage;
  const struct {
    Stage stage;
    std::size_t index;
    const char *name;
    int want;
  } cases[] = {
      {Stage::BeforeJournal, static_cast<std::size_t>(-1), "before journal", 1},
      {Stage::JournalCommitted, static_cast<std::size_t>(-1), "journal committed", 2},
      {Stage::TargetApplied, 0, "header applied, payload not", 2},
      {Stage::TargetApplied, 1, "both applied", 2},
      {Stage::TargetsSynced, static_cast<std::size_t>(-1), "targets synced", 2},
      {Stage::JournalRemoved, static_cast<std::size_t>(-1), "journal removed", 2},
  };
  for (const auto &c : cases) {
    const fs::path dir = root / ("kill-" + std::string(c.name));
    {
      SaveSlots slots(dir, 8, 10);
      check(slots.write_autosave(header_for(1), payload_for(1)),
            std::string(c.name) + ": seed");
    }
    const pid_t child = fork();
    check(child >= 0, std::string(c.name) + ": fork");
    if (child == 0) {
      files::set_file_group_stage_hook([&](Stage at, std::size_t i) {
        if (at == c.stage && i == c.index) {
          ::kill(::getpid(), SIGKILL);
          _exit(99);
        }
      });
      SaveSlots slots(dir, 8, 10);
      (void)slots.write_autosave(header_for(2), payload_for(2));
      _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    check(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL,
          std::string(c.name) + ": the child really died there");
    SaveSlots slots(dir, 8, 10);
    const auto loaded = slots.load_latest_autosave();
    check(coherent(loaded, c.want),
          std::string(c.name) + ": reloads generation " +
              std::to_string(c.want) + " whole, never mixed");
    check(coherent(slots.load_latest_autosave(), c.want),
          std::string(c.name) + ": a second reload agrees");
  }

  fs::remove_all(root, ec);
  if (failures == 0)
    std::printf("save_slots_test: all passed\n");
  return failures ? 1 : 0;
}

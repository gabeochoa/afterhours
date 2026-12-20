#include <afterhours/src/plugins/document_lifecycle.h>

#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace afterhours::documents;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
  if (!ok) {
    failures++;
    std::fprintf(stderr, "FAIL: %s\n", what);
  }
}
void put(const fs::path &path, const std::string &text) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << text;
}
} // namespace

int main() {
  std::error_code ec;
  const fs::path root = fs::temp_directory_path(ec) /
                        ("afh_documents_test_" + std::to_string(getpid()));
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);

  SavedVersion saved;
  check(!saved.dirty(0), "a fresh document is clean");
  check(saved.dirty(1) && saved.dirty(100), "any edit makes it dirty");
  saved.mark_saved(100);
  check(!saved.dirty(100) && saved.dirty(101),
        "a real save is clean until the next edit");
  saved.mark_unsaved();
  check(saved.dirty(100) && saved.dirty(0) && !saved.saved_version(),
        "a recovered document is dirty at every version");
  saved.mark_saved(101);
  check(!saved.dirty(101) && saved.saved_version() == 101,
        "saving the recovery cleans it");
  check(!SavedVersion(7).dirty(7) && SavedVersion(7).dirty(6),
        "a loaded document starts at its buffer version");

  for (const char *name : {"a.txt", "b.txt", "c.txt"})
    put(root / name, name);
  RecentFiles recent(3);
  check(recent.add(root / "a.txt") && recent.add(root / "b.txt") &&
            recent.add(root / "a.txt") && recent.paths().size() == 2 &&
            recent.paths()[0].filename() == "a.txt",
        "reopening a file moves it to the front");
  check(recent.add(root / "sub" / ".." / "b.txt") &&
            recent.paths().size() == 2 &&
            recent.paths()[0].filename() == "b.txt",
        "another spelling of the same path isn't a second entry");
  recent.add(root / "c.txt");
  recent.add(root / "d.txt");
  check(recent.paths().size() == 3 &&
            recent.paths()[2].filename() == "b.txt" &&
            !recent.add("") && !recent.add(fs::path("bad\nname")),
        "the list is capped and bad paths refuse");
  const fs::path recent_file = root / "recent.txt";
  check(recent.save(recent_file), "recent files save");
  check(RecentFiles::load(recent_file, 3).paths() == recent.paths(),
        "recent files round-trip");
  check(RecentFiles::load(root / "missing.txt").paths().empty(),
        "a missing recent file is an empty list");
  put(recent_file, "\n\n" + (root / "a.txt").string() + "\n" +
                       (root / "a.txt").string() + "\n" +
                       (root / "b.txt").string() + "\r\n");
  const auto messy = RecentFiles::load(recent_file, 10);
  check(messy.paths().size() == 2 &&
            messy.paths()[0].filename() == "a.txt" &&
            messy.paths()[1].filename() == "b.txt",
        "blank and duplicate lines don't break loading");
  check(recent.prune_missing() == 1 && recent.paths().size() == 2,
        "pruning drops only the file that isn't there");

  const fs::path base = root / "history";
  const std::string doc = (root / "notes.txt").string();
  constexpr std::int64_t DAY = 86400;
  constexpr std::int64_t START = 1797724200;
  for (int i = 0; i < 5; i++)
    check(write_snapshot(base, doc, "draft " + std::to_string(i),
                         START + i * DAY, 3)
              .has_value(),
          "snapshot writes");
  const auto pruned = list_snapshots(base, doc);
  check(pruned.size() == 3 && read_snapshot(pruned[0].path) == "draft 4" &&
            read_snapshot(pruned[2].path) == "draft 2",
        "pruning keeps the newest three, newest first");
  check(!write_snapshot(base, doc, "x", 0), "a snapshot needs a real time");

  const std::string busy = (root / "busy.txt").string();
  for (int i = 0; i < 12; i++)
    write_snapshot(base, busy, "save " + std::to_string(i), START, 0);
  const auto same_second = list_snapshots(base, busy);
  check(same_second.size() == 12 &&
            read_snapshot(same_second[0].path) == "save 11" &&
            read_snapshot(same_second[1].path) == "save 10" &&
            read_snapshot(same_second[11].path) == "save 0",
        "same-second snapshots keep their real order past -9");
  put(snapshot_dir(base, busy) / "index.txt", "stale log");
  put(snapshot_dir(base, busy) / "2026-not-a-stamp.txt", "junk");
  check(list_snapshots(base, busy).size() == 12,
        "an index or a stray file isn't a snapshot");
  check(snapshot_dir(base, "/one/notes.txt") !=
                snapshot_dir(base, "/two/notes.txt") &&
            snapshot_dir(base, "../../etc/passwd").parent_path() == base,
        "same names stay apart and no name escapes the base");
  write_snapshot(base, "", "héllo world, again!", START, 0);
  const auto untitled = list_snapshots(base, "");
  check(untitled.size() == 1 && untitled[0].words == 3 &&
            untitled[0].bytes == std::string("héllo world, again!").size() &&
            !read_snapshot(root / "nope.txt"),
        "words and bytes are listed, missing snapshots refuse");

  const fs::path save = root / "doc.wpdoc";
  const fs::path recovery = root / "autosave.wpdoc";
  check(!recovery_candidate(save, recovery), "no recovery, no offer");
  check(write_recovery(recovery, "unsaved work"), "recovery writes");
  check(recovery_candidate("", recovery) == recovery &&
            recovery_candidate(save, recovery) == recovery,
        "an untitled or never-saved document recovers");
  put(save, "saved work");
  const auto now = fs::file_time_type::clock::now();
  fs::last_write_time(save, now, ec);
  fs::last_write_time(recovery, now - std::chrono::seconds(10), ec);
  check(!recovery_candidate(save, recovery),
        "a recovery older than the save isn't offered");
  fs::last_write_time(recovery, now, ec);
  check(!recovery_candidate(save, recovery),
        "a recovery exactly as old as the save isn't offered");
  fs::last_write_time(recovery, now + std::chrono::seconds(10), ec);
  check(recovery_candidate(save, recovery) == recovery,
        "a newer recovery is offered");
  check(clear_recovery(recovery) && !recovery_candidate(save, recovery) &&
            clear_recovery(recovery),
        "a real save clears the recovery, twice harmlessly");

  fs::remove_all(root, ec);
  if (failures == 0)
    std::printf("document_lifecycle_test: all passed\n");
  return failures ? 1 : 0;
}

// files_file_group_test.cpp
// files::write_file_group / recover_file_group. The protocol only earns its
// keep in the windows where a process dies, so most cases fork a child,
// SIGKILL it at a named stage boundary, and then reload in the parent. The
// pair under test mirrors a map submission: a sheet plus the progress file
// that counts it. Reload must give the previous pair or the new pair, never
// a mixture and never a double-counted submission.

#include <afterhours/src/plugins/files.h>

#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using afterhours::files;
using Stage = files::FileGroupStage;
using Recovery = files::FileGroupRecovery;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static const std::string SHEET_OLD = "sheet: blank\n";
static const std::string PROGRESS_OLD = "submissions: 0\n";
static const std::string SHEET_NEW = "sheet: submitted A\n";
static const std::string PROGRESS_NEW = "submissions: 1\nlast: A\n";

struct Save {
  fs::path dir;
  fs::path journal;
  fs::path sheet;
  fs::path progress;
};

static Save make_save(const fs::path &root, const std::string &name) {
  Save s;
  s.dir = root / name;
  s.journal = s.dir / "save.afh-journal";
  s.sheet = s.dir / "sheet.txt";
  s.progress = s.dir / "progress.txt";
  std::error_code ec;
  fs::create_directories(s.dir, ec);
  return s;
}

static std::string read_or(const fs::path &p, const char *fallback) {
  auto got = files::read_string(p);
  return got ? *got : fallback;
}

static std::string read_raw(const fs::path &p) {
  std::ifstream in(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

static void write_raw(const fs::path &p, const std::string &bytes) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << bytes;
}

static int submissions(const std::string &progress) {
  const std::string key = "submissions: ";
  const size_t at = progress.find(key);
  if (at == std::string::npos)
    return -1;
  return std::stoi(progress.substr(at + key.size()));
}

static void expect_pair(const Save &s, bool want_new, const std::string &where) {
  const std::string sheet = read_or(s.sheet, "<missing>");
  const std::string progress = read_or(s.progress, "<missing>");
  check(sheet == (want_new ? SHEET_NEW : SHEET_OLD),
        where + ": sheet is the " + (want_new ? "new" : "previous") + " one");
  check(progress == (want_new ? PROGRESS_NEW : PROGRESS_OLD),
        where + ": progress belongs to that same sheet");
  check(submissions(progress) == (want_new ? 1 : 0),
        where + ": the submission is counted exactly " +
            (want_new ? std::string("once") : std::string("zero times")));
}

static bool write_new_pair(const Save &s) {
  return files::write_file_group(
      s.journal, {{s.sheet, SHEET_NEW}, {s.progress, PROGRESS_NEW}});
}

static void seed_old_pair(const Save &s) {
  check(files::write_string_atomic(s.sheet, SHEET_OLD), "seed sheet");
  check(files::write_string_atomic(s.progress, PROGRESS_OLD), "seed progress");
}

// Fork a child that runs `action` and SIGKILLs itself when the group writer
// reaches `stage` (and `index`, for TargetApplied). The parent proves the
// child really died by signal rather than finishing the work first.
static void run_killed(Stage stage, size_t index,
                       const std::function<void()> &action,
                       const std::string &where) {
  const pid_t child = fork();
  check(child >= 0, where + ": fork succeeds");
  if (child == 0) {
    files::set_file_group_stage_hook(
        [stage, index](Stage at, size_t i) {
          if (at == stage && i == index) {
            ::kill(::getpid(), SIGKILL);
            _exit(99);
          }
        });
    action();
    _exit(0);
  }
  int status = 0;
  waitpid(child, &status, 0);
  check(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL,
        where + ": child was killed at the stage, not allowed to finish");
}

static const size_t NO_INDEX = static_cast<size_t>(-1);

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  printf("=== files file group tests ===\n\n");

  std::error_code ec;
  const fs::path root = fs::temp_directory_path(ec) /
                        ("afh_file_group_test_" + std::to_string(getpid()));
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);

  // 1. Happy path: three files across directories, including binary and
  //    empty contents and paths that don't exist yet.
  {
    const Save s = make_save(root, "happy");
    const fs::path binary = s.dir / "nested" / "sheet.bin";
    const fs::path empty = s.dir / "other" / "empty.txt";
    const fs::path unicode = s.dir / "saves ü" / "prögress.txt";
    const std::string payload("a\0b\0c", 5);
    check(files::write_file_group(s.dir / "journals" / "save.afh-journal",
                                  {{binary, payload},
                                   {empty, ""},
                                   {unicode, PROGRESS_NEW}}),
          "group write succeeds");
    check(read_raw(binary) == payload, "binary contents survive the journal");
    check(fs::exists(empty, ec) && read_raw(empty).empty(),
          "an empty member stays empty");
    check(read_raw(unicode) == PROGRESS_NEW, "unicode paths survive");
    check(!fs::exists(s.dir / "journals" / "save.afh-journal", ec),
          "no journal is left behind");
    check(files::recover_file_group(s.dir / "journals" / "save.afh-journal") ==
              Recovery::Clean,
          "recovery after success is Clean");
  }

  // 2. Kill the writer between every stage. Before the journal commits, the
  //    previous pair is the only pair on disk. From the commit on, recovery
  //    must finish the new pair no matter how far the writer got.
  struct StageCase {
    const char *name;
    Stage stage;
    size_t index;
    std::string disk_sheet;    // what a raw read sees before recovery
    std::string disk_progress;
    Recovery status;           // what recovery then reports
    bool want_new;
  };
  const std::vector<StageCase> write_stages = {
      {"before-journal", Stage::BeforeJournal, NO_INDEX, SHEET_OLD,
       PROGRESS_OLD, Recovery::Clean, false},
      {"journal-committed", Stage::JournalCommitted, NO_INDEX, SHEET_OLD,
       PROGRESS_OLD, Recovery::Recovered, true},
      // The Cartographer window: sheet saved, progress not yet.
      {"between-writes", Stage::TargetApplied, 0, SHEET_NEW, PROGRESS_OLD,
       Recovery::Recovered, true},
      {"targets-applied", Stage::TargetApplied, 1, SHEET_NEW, PROGRESS_NEW,
       Recovery::Recovered, true},
      {"targets-synced", Stage::TargetsSynced, NO_INDEX, SHEET_NEW,
       PROGRESS_NEW, Recovery::Recovered, true},
      {"journal-removed", Stage::JournalRemoved, NO_INDEX, SHEET_NEW,
       PROGRESS_NEW, Recovery::Clean, true},
  };
  for (const auto &c : write_stages) {
    const Save s = make_save(root, std::string("kill-write-") + c.name);
    seed_old_pair(s);
    run_killed(c.stage, c.index, [&] { (void)write_new_pair(s); }, c.name);
    check(read_or(s.sheet, "<missing>") == c.disk_sheet,
          std::string(c.name) + ": raw sheet matches the stage");
    check(read_or(s.progress, "<missing>") == c.disk_progress,
          std::string(c.name) + ": raw progress matches the stage");
    check(files::recover_file_group(s.journal) == c.status,
          std::string(c.name) + ": recovery reports the expected status");
    expect_pair(s, c.want_new, std::string(c.name) + " after reload");
    check(!fs::exists(s.journal, ec),
          std::string(c.name) + ": journal is retired");
    // Reloading again must change nothing, counted submissions included.
    check(files::recover_file_group(s.journal) == Recovery::Clean,
          std::string(c.name) + ": a second recovery is Clean");
    expect_pair(s, c.want_new, std::string(c.name) + " after second reload");
  }

  // 3. Recovery itself can be killed between every stage. Replay writes
  //    whole files rather than applying deltas, so running it again always
  //    lands on the new pair with the submission counted once.
  const std::vector<std::pair<const char *, std::pair<Stage, size_t>>>
      recovery_stages = {
          {"replay-between-writes", {Stage::TargetApplied, 0}},
          {"replay-targets-applied", {Stage::TargetApplied, 1}},
          {"replay-targets-synced", {Stage::TargetsSynced, NO_INDEX}},
          {"replay-journal-removed", {Stage::JournalRemoved, NO_INDEX}},
      };
  for (const auto &[name, at] : recovery_stages) {
    const Save s = make_save(root, std::string("kill-") + name);
    seed_old_pair(s);
    run_killed(Stage::TargetApplied, 0, [&] { (void)write_new_pair(s); },
               std::string(name) + " setup");
    run_killed(at.first, at.second,
               [&] { (void)files::recover_file_group(s.journal); }, name);
    const Recovery expected = at.first == Stage::JournalRemoved
                                  ? Recovery::Clean
                                  : Recovery::Recovered;
    check(files::recover_file_group(s.journal) == expected,
          std::string(name) + ": the next recovery finishes the job");
    expect_pair(s, true, std::string(name) + " after reload");
    check(files::recover_file_group(s.journal) == Recovery::Clean,
          std::string(name) + ": replaying once more changes nothing");
    expect_pair(s, true, std::string(name) + " after extra replay");
  }

  // 4. A corrupt or truncated journal fails closed. The disk holds a
  //    mixture, so guessing either way could miscount the submission; the
  //    only safe answer is to touch nothing and say so. A newer journal
  //    version is preserved the same way rather than called corrupt.
  struct Damage {
    const char *name;
    std::function<std::string(std::string)> apply;
    Recovery status;
  };
  const std::vector<Damage> damages = {
      {"empty", [](std::string) { return std::string(); }, Recovery::Corrupt},
      {"truncated-half",
       [](std::string b) { return b.substr(0, b.size() / 2); },
       Recovery::Corrupt},
      {"truncated-checksum",
       [](std::string b) { return b.substr(0, b.size() - 1); },
       Recovery::Corrupt},
      {"missing-commit-marker",
       [](std::string b) { return b.substr(0, b.size() - 32); },
       Recovery::Corrupt},
      {"bit-flip",
       [](std::string b) {
         b[b.size() / 2] = static_cast<char>(b[b.size() / 2] ^ 0xFF);
         return b;
       },
       Recovery::Corrupt},
      {"trailing-garbage",
       [](std::string b) { return b + "x"; }, Recovery::Corrupt},
      {"zeroed",
       [](std::string b) { return std::string(b.size(), '\0'); },
       Recovery::Corrupt},
      {"not-a-journal",
       [](std::string) { return std::string("{\"sheet\":1}"); },
       Recovery::Corrupt},
      {"newer-version",
       [](std::string b) {
         const size_t at = b.find("/1\n");
         if (at != std::string::npos)
           b[at + 1] = '2';
         return b;
       },
       Recovery::Unsupported},
  };
  for (const auto &d : damages) {
    const Save s = make_save(root, std::string("damaged-") + d.name);
    seed_old_pair(s);
    run_killed(Stage::TargetApplied, 0, [&] { (void)write_new_pair(s); },
               std::string(d.name) + " setup");
    const std::string damaged = d.apply(read_raw(s.journal));
    write_raw(s.journal, damaged);
    check(files::recover_file_group(s.journal) == d.status,
          std::string(d.name) + ": recovery fails closed");
    check(read_raw(s.journal) == damaged,
          std::string(d.name) + ": the journal is preserved byte for byte");
    check(read_or(s.sheet, "") == SHEET_NEW &&
              read_or(s.progress, "") == PROGRESS_OLD,
          std::string(d.name) + ": recovery touched neither file");
    check(!write_new_pair(s),
          std::string(d.name) + ": a new group won't overwrite the journal");
    check(read_raw(s.journal) == damaged &&
              read_or(s.progress, "") == PROGRESS_OLD,
          std::string(d.name) + ": the refused group changed nothing");
  }

  // 5. A journal that can't finish replaying yet reports Failed and keeps
  //    the journal, so the caller knows not to load the pair. Once the
  //    blocker goes away, the same recovery succeeds.
  {
    const Save s = make_save(root, "replay-blocked");
    seed_old_pair(s);
    run_killed(Stage::TargetApplied, 0, [&] { (void)write_new_pair(s); },
               "blocked setup");
    fs::remove(s.progress, ec);
    fs::create_directories(s.progress, ec);
    check(files::recover_file_group(s.journal) == Recovery::Failed,
          "a directory in the way makes recovery Failed");
    check(fs::exists(s.journal, ec), "the journal survives the failure");
    fs::remove_all(s.progress, ec);
    check(files::recover_file_group(s.journal) == Recovery::Recovered,
          "recovery succeeds once the blocker is gone");
    expect_pair(s, true, "blocked replay after retry");
  }
  if (geteuid() != 0) {
    const Save s = make_save(root, "journal-unreadable");
    seed_old_pair(s);
    run_killed(Stage::TargetApplied, 0, [&] { (void)write_new_pair(s); },
               "unreadable setup");
    fs::permissions(s.journal, fs::perms::none, ec);
    check(files::recover_file_group(s.journal) == Recovery::Failed,
          "an unreadable journal is Failed, not Clean or Corrupt");
    fs::permissions(s.journal,
                    fs::perms::owner_read | fs::perms::owner_write, ec);
    check(files::recover_file_group(s.journal) == Recovery::Recovered,
          "recovery works once the journal can be read");
    expect_pair(s, true, "unreadable journal after retry");
  }

  // 6. The next group finishes a pending one first, even when its members
  //    differ. Discarding the old journal would lose the submission.
  {
    const Save s = make_save(root, "next-group");
    seed_old_pair(s);
    run_killed(Stage::TargetApplied, 0, [&] { (void)write_new_pair(s); },
               "next-group setup");
    check(files::write_file_group(s.journal, {{s.dir / "extra.txt", "extra"}}),
          "the next group succeeds");
    expect_pair(s, true, "pending pair after the next group");
    check(read_or(s.dir / "extra.txt", "") == "extra",
          "the next group's own file landed");
    check(!fs::exists(s.journal, ec), "no journal remains");
  }

  // 7. First save: there's no previous pair to fall back to, so recovery
  //    has to create both files from the journal alone. Leftover atomic-write
  //    temps from a torn temp write don't confuse it, and the temp sweep
  //    that init() runs must never take the journal with it.
  {
    const Save s = make_save(root, "first-save");
    run_killed(Stage::JournalCommitted, NO_INDEX,
               [&] { (void)write_new_pair(s); }, "first-save");
    check(!fs::exists(s.sheet, ec) && !fs::exists(s.progress, ec),
          "nothing existed before recovery");
    write_raw(s.dir / ("sheet.txt.1.0" + std::string(files::TEMP_SUFFIX)),
              "half-written gar");
    write_raw(s.dir / ("save.afh-journal.1.0" +
                       std::string(files::TEMP_SUFFIX)),
              "half-written gar");
    files::sweep_temp_files(s.dir);
    check(fs::exists(s.journal, ec), "the sweep leaves the journal alone");
    check(files::recover_file_group(s.journal) == Recovery::Recovered,
          "recovery creates the first pair");
    expect_pair(s, true, "first save after reload");
  }

  // 8. A journal written from relative paths still recovers the right files
  //    when the next process starts somewhere else.
  {
    const Save s = make_save(root, "relative");
    seed_old_pair(s);
    run_killed(Stage::TargetApplied, 0,
               [&] {
                 std::error_code child_ec;
                 fs::current_path(s.dir, child_ec);
                 (void)files::write_file_group(
                     "save.afh-journal",
                     {{"sheet.txt", SHEET_NEW},
                      {"progress.txt", PROGRESS_NEW}});
               },
               "relative paths");
    check(files::recover_file_group(s.journal) == Recovery::Recovered,
          "recovery from another directory succeeds");
    expect_pair(s, true, "relative paths after reload");
  }

  // 9. A journal that can't be written in the first place leaves the
  //    previous pair alone, because no target is touched before the commit.
  {
    const Save s = make_save(root, "journal-full");
    seed_old_pair(s);
    rlimit old{};
    getrlimit(RLIMIT_FSIZE, &old);
    rlimit small = old;
    small.rlim_cur = 4096;
    std::signal(SIGXFSZ, SIG_IGN);
    setrlimit(RLIMIT_FSIZE, &small);
    const bool ok = files::write_file_group(
        s.journal,
        {{s.sheet, std::string(64 * 1024, 'x')}, {s.progress, PROGRESS_NEW}});
    setrlimit(RLIMIT_FSIZE, &old);
    std::signal(SIGXFSZ, SIG_DFL);
    check(!ok, "a group that runs out of space reports failure");
    check(!fs::exists(s.journal, ec), "no half journal is committed");
    expect_pair(s, false, "failed journal write");
  }

  // 10. Invalid groups are refused before anything moves, journal included.
  {
    const Save s = make_save(root, "invalid");
    seed_old_pair(s);
    check(!files::write_file_group(s.journal, {}), "an empty group is refused");
    check(!files::write_file_group(
              s.journal, {{s.sheet, SHEET_NEW}, {s.dir / "./sheet.txt", "x"}}),
          "a duplicated target is refused, aliases included");
    check(!files::write_file_group(s.journal, {{s.journal, "x"}}),
          "the journal can't be its own member");
    check(!files::write_file_group(s.journal, {{fs::path(), "x"}}),
          "an empty target path is refused");
    const fs::path blocked = s.dir / "blocked";
    fs::create_directories(blocked, ec);
    check(!files::write_file_group(
              s.journal, {{s.sheet, SHEET_NEW}, {blocked, "x"}}),
          "a directory target is refused before the commit");
    check(!files::write_file_group(
              s.journal, {{s.sheet / "under-a-file.txt", "x"}}),
          "a member under a regular file is refused");
    check(!fs::exists(s.journal, ec), "refused groups leave no journal");
    expect_pair(s, false, "refused groups");

    const fs::path journal_dir = s.dir / "journal-is-a-directory";
    fs::create_directories(journal_dir, ec);
    check(!files::write_file_group(journal_dir, {{s.sheet, SHEET_NEW}}),
          "a directory can't serve as the journal");
    check(files::recover_file_group(journal_dir) == Recovery::Corrupt,
          "recovering a directory fails closed");
    expect_pair(s, false, "directory journal");
  }

  // 11. The journal is read from disk, never through the virtual-file
  //     callbacks that serve asset packs. A pack must not be able to invent
  //     a pending save, or hide a real one.
  {
    const Save s = make_save(root, "virtual");
    seed_old_pair(s);
    files::set_load_file_text_callback(
        [](const fs::path &) -> std::optional<std::string> {
          return std::string("pack bytes, not a journal");
        });
    check(files::recover_file_group(s.journal) == Recovery::Clean,
          "a virtual file doesn't invent a journal");
    files::set_load_file_text_callback(nullptr);
    expect_pair(s, false, "virtual journal");
  }

  // 12. Competing groups in one process serialize instead of interleaving
  //     their journals, so the survivor is always one whole pair.
  {
    const Save s = make_save(root, "threads");
    seed_old_pair(s);
    constexpr int writers = 6;
    std::vector<std::thread> threads;
    std::atomic<int> failed{0};
    for (int i = 0; i < writers; i++)
      threads.emplace_back([&, i] {
        for (int round = 0; round < 3; round++)
          if (!files::write_file_group(
                  s.journal,
                  {{s.sheet, "sheet: " + std::to_string(i) + "\n"},
                   {s.progress, "submissions: " + std::to_string(i) +
                                     "\nlast: " + std::to_string(i) + "\n"}}))
            failed++;
      });
    for (auto &t : threads)
      t.join();
    check(failed == 0, "every competing group succeeds");
    const std::string sheet = read_or(s.sheet, "");
    const std::string progress = read_or(s.progress, "");
    const int owner = submissions(progress);
    check(owner >= 0 && owner < writers,
          "progress names one of the writers");
    check(sheet == "sheet: " + std::to_string(owner) + "\n",
          "the sheet belongs to that same writer");
    check(!fs::exists(s.journal, ec), "competing groups leave no journal");
  }

  // 13. Recovery with no journal at all, including a save directory that
  //     doesn't exist yet, is Clean and creates nothing.
  {
    const fs::path missing = root / "never-saved" / "save.afh-journal";
    check(files::recover_file_group(missing) == Recovery::Clean,
          "a missing journal is Clean");
    check(!fs::exists(root / "never-saved", ec),
          "recovery doesn't create the save directory");
  }

  fs::remove_all(root, ec);

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}


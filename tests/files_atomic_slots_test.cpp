// files_atomic_slots_test.cpp
// The save-system pieces around the atomic writer: an exclusive slot lock, a
// cleanup verb for one slot's temps, and a result that names the step that
// failed. The fault seam drives every step into its real failure path, and
// a forked child holds the lock, because a lock tested only inside one
// process hasn't been tested against the thing it's for.

#include <afterhours/src/plugins/files.h>

#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using afterhours::files;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static std::vector<std::string> names_in(const fs::path &dir) {
  std::vector<std::string> names;
  std::error_code ec;
  for (const auto &e : fs::directory_iterator(dir, ec))
    names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  return names;
}

int main() {
  printf("=== files atomic slots ===\n");
  std::error_code ec;
  const fs::path root = fs::temp_directory_path(ec) /
                        ("afh_atomic_slots_" + std::to_string(getpid()));
  fs::remove_all(root, ec);
  fs::create_directories(root, ec);
  const fs::path slot = root / "save.json";

  // --- every step can fail, and says which one it was -----------------------
  check(files::write_string_atomic(slot, "original"), "seed write");
  const files::AtomicWriteStep steps[] = {
      files::AtomicWriteStep::CreateTemp, files::AtomicWriteStep::CopyMode,
      files::AtomicWriteStep::Write,      files::AtomicWriteStep::SyncFile,
      files::AtomicWriteStep::Close,      files::AtomicWriteStep::Rename,
  };
  for (const auto step : steps) {
    const std::string name = files::atomic_write_step_name(step);
    files::set_atomic_write_fault_hook(
        [step](files::AtomicWriteStep asked, const fs::path &) {
          return asked == step ? std::string("injected") : std::string();
        });
    const auto result = files::write_string_atomic_checked(slot, "newer");
    files::set_atomic_write_fault_hook({});
    check(!result.ok && result.failed_step == step &&
              result.error == "injected" && !result.replaced,
          name + ": the result names the step and carries the error");
    const auto got = files::read_string(slot);
    check(got && *got == "original", name + ": the original file is intact");
    check(names_in(root) == std::vector<std::string>{"save.json"},
          name + ": the writer removed its own temp");
    printf("  %-16s failed as %-16s original intact\n", name.c_str(),
           files::atomic_write_step_name(result.failed_step));
  }

  // Directory sync is the one failure that can't leave the original alone,
  // and pretending otherwise would be the old bug in a new costume.
  {
    files::set_atomic_write_fault_hook(
        [](files::AtomicWriteStep asked, const fs::path &) {
          return asked == files::AtomicWriteStep::SyncDirectory
                     ? std::string("injected")
                     : std::string();
        });
    const auto result = files::write_string_atomic_checked(slot, "landed");
    const bool bool_spelling =
        files::write_string_atomic(root / "other.json", "landed too");
    files::set_atomic_write_fault_hook({});
    check(!result.ok &&
              result.failed_step == files::AtomicWriteStep::SyncDirectory &&
              result.replaced,
          "a failed directory sync is a failure, and says the file replaced");
    check(!bool_spelling,
          "the bool spelling stops calling that success too");
    const auto got = files::read_string(slot);
    check(got && *got == "landed",
          "the new contents are what's there, durability is what isn't");
    const auto good = files::write_string_atomic_checked(slot, "original");
    check(good.ok && good.replaced &&
              good.failed_step == files::AtomicWriteStep::None &&
              good.error.empty(),
          "clearing the hook gives a clean result");
  }

  // A real failure, not an injected one, names its step as well.
  {
    const fs::path blocked = root / "blocked";
    fs::create_directories(blocked, ec);
    const auto result = files::write_string_atomic_checked(blocked, "nope");
    check(!result.ok && result.failed_step == files::AtomicWriteStep::Rename &&
              !result.error.empty(),
          "renaming over a directory reports Rename with the system's words");
  }

  // --- one slot's temps, and only that slot's --------------------------------
  {
    const char *mine[] = {"save.json.4242.0.afh-tmp", "save.json.4242.7.afh-tmp",
                          "save.json.afh-tmp"};
    const char *theirs[] = {"save.json.bak.4242.0.afh-tmp",
                            "save2.json.4242.0.afh-tmp",
                            "save.json.tmp",
                            "save.json.notapid.0.afh-tmp",
                            "save.json.4242.afh-tmp"};
    for (const char *name : mine)
      std::ofstream(root / name) << "temp";
    for (const char *name : theirs)
      std::ofstream(root / name) << "keep";
    std::ofstream(root / "save.json.bak") << "backup";

    check(files::remove_temp_files_for(slot) == 3,
          "cleanup removes this slot's three temps, legacy name included");
    bool kept = fs::exists(slot, ec) && fs::exists(root / "save.json.bak", ec);
    for (const char *name : theirs)
      kept = kept && fs::exists(root / name, ec);
    check(kept, "the save, its backup, and every neighbour's file stay");
    check(files::remove_temp_files_for(slot) == 0, "a second cleanup is a no-op");
    check(files::remove_temp_files_for(root / "nope" / "save.json") == 0,
          "a missing directory is a no-op");
  }

  // --- the lock, against another open file and another process --------------
  {
    files::SlotLock held = files::try_lock_slot(slot);
    check(held.locked(), "the first holder gets the slot");
    check(fs::exists(files::slot_lock_path(slot), ec),
          "the lock lives beside the slot, not on the save");
    files::SlotLock second = files::try_lock_slot(slot);
    check(!second.locked() &&
              second.status == files::SlotLockStatus::HeldByAnother,
          "a second holder is told somebody has it, not that it failed");
    files::SlotLock other = files::try_lock_slot(root / "save2.json");
    check(other.locked(), "a different slot isn't contended");
    other.unlock();

    // The writer replaces the save by rename while the lock is held. A lock
    // on the save's own inode would stop protecting anything right here.
    check(files::write_string_atomic(slot, "rewritten"),
          "the holder can rewrite the slot");
    check(files::try_lock_slot(slot).status ==
              files::SlotLockStatus::HeldByAnother,
          "and the lock still holds after the rename");

    files::SlotLock moved = std::move(held);
    check(!held.locked() && moved.locked(), "moving transfers the lock");
    moved.unlock();
    check(fs::exists(files::slot_lock_path(slot), ec),
          "the lock file stays, because deleting it is the classic race");
    check(files::try_lock_slot(slot).locked(),
          "unlocking lets the next holder in");
  }
  {
    // A child takes the slot and keeps it until it's told to go, so the
    // contention below is between processes rather than between descriptors.
    int ready[2];
    int go[2];
    check(pipe(ready) == 0 && pipe(go) == 0, "pipes for the child");
    const pid_t child = fork();
    if (child == 0) {
      files::SlotLock lock = files::try_lock_slot(slot);
      const char byte = lock.locked() ? 'y' : 'n';
      (void)!write(ready[1], &byte, 1);
      char in = 0;
      (void)!read(go[0], &in, 1);
      _exit(0); // dies holding it: the operating system releases the lock
    }
    char byte = 0;
    check(read(ready[0], &byte, 1) == 1 && byte == 'y',
          "the child process took the slot");
    check(files::try_lock_slot(slot).status ==
              files::SlotLockStatus::HeldByAnother,
          "and this process can't have it while the child lives");
    (void)!write(go[1], "x", 1);
    int status = 0;
    waitpid(child, &status, 0);
    check(files::try_lock_slot(slot).locked(),
          "a holder that dies doesn't leave the slot locked");
    close(ready[0]); close(ready[1]); close(go[0]); close(go[1]);
  }
  {
    // The waiting spelling waits. 300ms in the child, and the parent has to
    // come back with the lock rather than with HeldByAnother.
    int ready[2];
    check(pipe(ready) == 0, "pipe for the waiting child");
    const pid_t child = fork();
    if (child == 0) {
      files::SlotLock lock = files::try_lock_slot(slot);
      const char byte = lock.locked() ? 'y' : 'n';
      (void)!write(ready[1], &byte, 1);
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      _exit(0);
    }
    char byte = 0;
    check(read(ready[0], &byte, 1) == 1 && byte == 'y', "the child has it again");
    const auto start = std::chrono::steady_clock::now();
    files::SlotLock lock = files::lock_slot(slot);
    const long waited = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - start)
                            .count();
    printf("  lock_slot waited %ld ms for a child holding 300 ms\n", waited);
    check(lock.locked() && waited >= 100,
          "lock_slot waits for the other process and then gets the slot");
    waitpid(child, nullptr, 0);
    close(ready[0]); close(ready[1]);
  }
  {
    const fs::path nested = root / "deep" / "slot.json";
    check(files::try_lock_slot(nested).locked(),
          "locking creates the slot's directory");
    check(!files::try_lock_slot("").locked(), "an empty path isn't a lock");
  }

  fs::remove_all(root, ec);
  printf("files_atomic_slots_test: %d/%d\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

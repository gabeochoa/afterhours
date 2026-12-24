// files_atomic_write_test.cpp
// files::write_string_atomic / read_string. The interesting cases are the
// failure ones: a failed write must leave the original intact and drop its
// temp.

#include <afterhours/src/plugins/files.h>

#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using afterhours::files;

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

static bool has_temp_siblings(const fs::path &dir) {
  const std::string suffix = files::TEMP_SUFFIX;
  std::error_code ec;
  for (const auto &e : fs::directory_iterator(dir, ec)) {
    const std::string name = e.path().filename().string();
    if (name.size() > suffix.size() &&
        name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
      return true;
  }
  return false;
}

int main() {
  printf("=== files atomic write tests ===\n\n");

  std::error_code ec;
  const fs::path root = fs::temp_directory_path(ec) /
                       ("afh_atomic_write_test_" + std::to_string(getpid()));
  // The streaming writer over the same core. Small runs, a chunk bigger
  // than the buffer, binary, and a reader during the write: the target is
  // the old file until commit, however much has been handed over.
  {
    const fs::path dir = root / "stream";
    const fs::path p = dir / "doc.rtf";
    check(files::write_string_atomic(p, "old"), "seed stream target");

    std::string want;
    bool wrote = true;
    std::uint64_t handed = 0;
    {
      files::AtomicWriter out(p);
      check(static_cast<bool>(out), "streaming writer opens");
      for (int i = 0; i < 2000; i++) {
        const std::string run = "\\par run " + std::to_string(i) + " ";
        wrote = out.write(run) && wrote;
        want += run;
      }
      const std::string big(files::AtomicWriter::BUFFER_BYTES * 3, 'q');
      wrote = out.write(big) && wrote;
      want += big;
      const std::string binary("a\0b", 3);
      wrote = out.write(std::span<const std::uint8_t>(
                  reinterpret_cast<const std::uint8_t *>(binary.data()),
                  binary.size())) &&
              wrote;
      want += binary;
      handed = out.bytes_written();

      auto during = files::read_string(p);
      check(during.has_value() && *during == "old",
            "the target is still the old file before commit");
      check(out.commit(), "streaming commit succeeds");
      check(!out.commit(), "a second commit is refused");
      check(!out.write("late"), "writing after commit is refused");
      check(out.error().empty(), "a committed writer has no error");
    }
    check(wrote, "every chunk was accepted");
    check(handed == want.size(), "bytes_written counts what was handed over");
    auto got = files::read_string(p);
    check(got.has_value() && *got == want,
          "runs, an over-buffer chunk and NULs land in order");
    check(!has_temp_siblings(dir), "streaming leaves no temp");
  }

  // Destruction without commit is the early return, and abort() the
  // spelled-out one. Neither may touch the target.
  {
    const fs::path dir = root / "stream_abort";
    const fs::path p = dir / "doc.rtf";
    check(files::write_string_atomic(p, "keep"), "seed abort target");
    {
      files::AtomicWriter out(p);
      check(out.write(std::string(128 * 1024, 'x')),
            "uncommitted chunks are accepted");
    }
    auto got = files::read_string(p);
    check(got.has_value() && *got == "keep",
          "an uncommitted writer leaves the original");
    check(!has_temp_siblings(dir), "an uncommitted writer drops its temp");

    files::AtomicWriter out(p);
    check(out.write("never"), "chunk before abort");
    out.abort();
    check(!out.write("more") && !out.commit(),
          "an aborted writer stays aborted");
    check(out.error().empty(), "an asked-for abort is not an error");
    got = files::read_string(p);
    check(got.has_value() && *got == "keep", "abort leaves the original");
  }

  // A move hands over the temp rather than aborting it on the way out.
  {
    const fs::path p = root / "stream_move" / "doc.txt";
    files::AtomicWriter first(p);
    check(first.write("moved "), "chunk before the move");
    files::AtomicWriter second(std::move(first));
    check(!first.write("stale"), "the moved-from writer is done");
    check(second.write("writer") && second.commit(),
          "the moved-to writer commits");
    auto got = files::read_string(p);
    check(got.has_value() && *got == "moved writer",
          "the buffer crossed the move with the temp");
  }

  // Failure injection, the real kind: RLIMIT_FSIZE makes the write itself
  // fail partway through a stream. The failure has to be sticky, because
  // a commit that renamed the partial temp would be worse than the error.
  {
    const fs::path dir = root / "stream_full";
    const fs::path p = dir / "doc.rtf";
    check(files::write_string_atomic(p, "original"), "seed full target");

    rlimit old{};
    getrlimit(RLIMIT_FSIZE, &old);
    rlimit small = old;
    small.rlim_cur = 4096;
    std::signal(SIGXFSZ, SIG_IGN);
    setrlimit(RLIMIT_FSIZE, &small);

    files::AtomicWriter out(p);
    bool accepted = true;
    for (int i = 0; i < 32 && accepted; i++)
      accepted = out.write(std::string(16 * 1024, 'x'));
    const bool committed = out.commit();

    setrlimit(RLIMIT_FSIZE, &old);
    std::signal(SIGXFSZ, SIG_DFL);

    check(!accepted, "a stream that runs out of space says so");
    check(!committed, "commit after a failed write renames nothing");
    check(out.error().rfind("write:", 0) == 0,
          "the error names the step that failed");
    auto got = files::read_string(p);
    check(got.has_value() && *got == "original",
          "the original survives a failed stream");
    check(!has_temp_siblings(dir), "a failed stream removes its temp");
  }

  // The other injected failure: everything writes, the rename cannot land.
  {
    const fs::path dir = root / "stream_blocked";
    fs::create_directories(dir / "blocked", ec);
    files::AtomicWriter out(dir / "blocked");
    check(out.write("nope"), "chunks write before the rename is tried");
    check(!out.commit(), "committing over a directory fails");
    check(out.error().rfind("rename:", 0) == 0,
          "the error names the rename");
    check(fs::is_directory(dir / "blocked", ec), "the directory is left alone");
    check(!has_temp_siblings(dir), "a failed rename removes its temp");
  }

  // Mode and empty streams go through the same core as the string write.
  {
    const fs::path p = root / "stream_private" / "doc.txt";
    check(files::write_string_atomic(p, "secret"), "seed private stream");
    fs::permissions(p, fs::perms::owner_read | fs::perms::owner_write, ec);
    files::AtomicWriter out(p);
    check(out.commit(), "an empty stream commits");
    auto got = files::read_string(p);
    check(got.has_value() && got->empty(), "an empty stream clears the file");
    check((fs::status(p, ec).permissions() & fs::perms::all) ==
              (fs::perms::owner_read | fs::perms::owner_write),
          "a 0600 file stays 0600 after a stream");
  }

  fs::remove_all(root, ec);
  fs::create_directories(root, ec);

  // 1. Round trip.
  {
    const fs::path p = root / "settings.json";
    check(files::write_string_atomic(p, "{\"a\":1}"), "write succeeds");
    auto got = files::read_string(p);
    check(got.has_value() && *got == "{\"a\":1}", "read returns what was written");
    check(!has_temp_siblings(root), "no .tmp is left behind on success");
  }

  // 2. Overwrite replaces rather than appends.
  {
    const fs::path p = root / "settings.json";
    check(files::write_string_atomic(p, "second"), "overwrite succeeds");
    auto got = files::read_string(p);
    check(got.has_value() && *got == "second", "overwrite replaces contents");
    check(!has_temp_siblings(root), "no .tmp after overwrite");
  }

  // 3. Missing file reads as nullopt so callers can fall back to defaults.
  {
    auto got = files::read_string(root / "does_not_exist.json");
    check(!got.has_value(), "reading a missing file returns nullopt");
  }

  // 4. Parent directories are created.
  {
    const fs::path p = root / "nested" / "deeper" / "f.txt";
    check(files::write_string_atomic(p, "x"), "write creates parent dirs");
    check(fs::exists(p, ec), "nested file exists");
  }

  // 5. Clearing a file is a real operation, not a no-op.
  {
    const fs::path p = root / "empty.txt";
    check(files::write_string_atomic(p, ""), "empty write succeeds");
    auto got = files::read_string(p);
    check(got.has_value() && got->empty(), "empty file reads back as empty");
  }

  // 6. A c_str()-based implementation would truncate at the first NUL.
  {
    const fs::path p = root / "binary.bin";
    const std::string payload("a\0b\0c", 5);
    check(files::write_string_atomic(p, payload), "binary write succeeds");
    auto got = files::read_string(p);
    check(got.has_value() && *got == payload && got->size() == 5,
          "embedded NULs survive the round trip");
  }

  // 7. Target is a directory, so the rename fails after the temp is written --
  //    the window where a plain ofstream would already have truncated the file.
  {
    const fs::path good = root / "keepme.json";
    check(files::write_string_atomic(good, "original"), "seed write succeeds");

    const fs::path blocked = root / "blocked";
    fs::create_directories(blocked, ec);
    check(!files::write_string_atomic(blocked, "nope"),
          "writing over a directory fails");
    check(fs::is_directory(blocked, ec), "the directory is left alone");
    check(!has_temp_siblings(root), "the temp is cleaned up after a failure");

    auto got = files::read_string(good);
    check(got.has_value() && *got == "original",
          "an unrelated file is untouched by the failed write");
  }

  {
    const fs::path p = root / "recover.json";
    check(files::write_string_atomic(p, "good"), "seed write succeeds");
    const std::string stale = p.string() + files::TEMP_SUFFIX;
    {
      std::ofstream out(stale, std::ios::binary);
      out << "half-written gar";
    }
    check(files::write_string_atomic(p, "newer"), "next write succeeds");
    auto after = files::read_string(p);
    check(after.has_value() && *after == "newer", "the new contents landed");
    check(fs::exists(stale, ec), "the stale temp is not someone else's write");
    check(files::sweep_temp_files(root) == 1, "sweep reclaims the stale temp");
  }

  // 9. Write-once paths never get a second write, so their temps would sit
  //    there forever -- sweep_temp_files is what actually reclaims them. It
  //    must not touch a caller's own .tmp, or the target files.
  {
    const fs::path dir = root / "cache";
    fs::create_directories(dir / "nested", ec);
    check(files::write_string_atomic(dir / "tx_1.json", "one"), "seed tx_1");
    {
      std::ofstream a(dir / ("tx_2.json" + std::string(files::TEMP_SUFFIX)));
      a << "orphan";
      std::ofstream b(dir / "nested" /
                      ("tx_3.json" + std::string(files::TEMP_SUFFIX)));
      b << "orphan";
      std::ofstream c(dir / "user_owned.tmp");
      c << "not ours";
    }

    const int removed = files::sweep_temp_files(dir);
    check(removed == 2, "sweep removes both orphaned temps, including nested");
    check(fs::exists(dir / "user_owned.tmp", ec),
          "sweep leaves a caller's own .tmp alone");
    auto kept = files::read_string(dir / "tx_1.json");
    check(kept.has_value() && *kept == "one", "sweep leaves real files alone");
    check(files::sweep_temp_files(root / "no_such_dir") == 0,
          "sweeping a missing dir is a no-op");
  }

  {
    const fs::path dir = root / "race";
    const fs::path p = dir / "shared.json";
    constexpr int writers = 8;
    constexpr int rounds = 4;
    std::vector<std::string> payloads;
    for (int i = 0; i < writers; i++)
      payloads.emplace_back(256 * 1024, static_cast<char>('a' + i));
    auto is_payload = [&](const std::string &s) {
      for (const auto &want : payloads)
        if (s == want)
          return true;
      return false;
    };

    std::atomic<int> failed_writes{0};
    std::atomic<int> torn_reads{0};
    std::atomic<bool> writing{true};
    std::thread reader([&] {
      while (writing) {
        auto got = files::read_string(p);
        if (got.has_value() && !is_payload(*got))
          torn_reads++;
      }
    });
    std::vector<std::thread> threads;
    for (int i = 0; i < writers; i++)
      threads.emplace_back([&, i] {
        for (int r = 0; r < rounds; r++)
          if (!files::write_string_atomic(p, payloads[i]))
            failed_writes++;
      });
    for (auto &t : threads)
      t.join();
    writing = false;
    reader.join();

    check(failed_writes == 0, "every competing write succeeds");
    check(torn_reads == 0, "a reader never sees a mixed or partial file");
    auto got = files::read_string(p);
    check(got.has_value() && is_payload(*got),
          "the target holds exactly one writer's payload");
    check(!has_temp_siblings(dir), "competing writers leave no temps");
  }

  {
    const fs::path dir = root / "full";
    const fs::path p = dir / "save.json";
    check(files::write_string_atomic(p, "original"), "seed write succeeds");

    rlimit old{};
    getrlimit(RLIMIT_FSIZE, &old);
    rlimit small = old;
    small.rlim_cur = 4096;
    std::signal(SIGXFSZ, SIG_IGN);
    setrlimit(RLIMIT_FSIZE, &small);
    const bool ok = files::write_string_atomic(p, std::string(64 * 1024, 'x'));
    setrlimit(RLIMIT_FSIZE, &old);
    std::signal(SIGXFSZ, SIG_DFL);

    check(!ok, "a write that runs out of space reports failure");
    auto got = files::read_string(p);
    check(got.has_value() && *got == "original",
          "the original survives a failed write");
    check(!has_temp_siblings(dir), "the failed write removes its temp");
  }

  {
    const fs::path p = root / "private.json";
    check(files::write_string_atomic(p, "secret"), "seed private file");
    fs::permissions(p, fs::perms::owner_read | fs::perms::owner_write, ec);
    check(files::write_string_atomic(p, "secret2"), "rewrite private file");
    check((fs::status(p, ec).permissions() & fs::perms::all) ==
              (fs::perms::owner_read | fs::perms::owner_write),
          "a 0600 file stays 0600 after a replace");
  }

  {
    const fs::path dir = root / "sweep_live";
    fs::create_directories(dir, ec);
    const pid_t child = fork();
    if (child == 0)
      _exit(0);
    waitpid(child, nullptr, 0);
    const std::string suffix = files::TEMP_SUFFIX;
    const fs::path live =
        dir / ("a.json." + std::to_string(getpid()) + ".0" + suffix);
    const fs::path dead =
        dir / ("b.json." + std::to_string(child) + ".0" + suffix);
    const fs::path legacy = dir / ("c.json" + suffix);
    for (const auto &f : {live, dead, legacy})
      std::ofstream(f) << "temp";

    check(files::sweep_temp_files(dir) == 2,
          "sweep removes the dead writer's and the legacy temp");
    check(fs::exists(live, ec), "a live writer's temp is left alone");
    check(!fs::exists(dead, ec), "a dead writer's temp is swept");
    check(!fs::exists(legacy, ec), "the legacy fixed-name temp is swept");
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

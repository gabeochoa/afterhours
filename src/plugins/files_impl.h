#pragma once

// The files bodies that are not platform folders: confined paths, the
// recoverable file group with its journal, and the temp sweep. Included
// by files.h in header-only mode, and by src/plugins/files.cpp in
// compiled mode, because that unit already exists and a files game
// already links it. The journal helpers were private members; they are
// a detail namespace here, so a unit that includes the header does not
// parse 366 lines of protocol to name a save path, and the class layout
// is what it was.

#include "files.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <fstream>
#include <mutex>
#include <utility>

#include "../logging.h"

namespace afterhours {
namespace files_detail {

using FileGroupWrite = files::FileGroupWrite;
using FileGroupRecovery = files::FileGroupRecovery;
using FileGroupStage = files::FileGroupStage;
using FileGroupStageHook = files::FileGroupStageHook;

inline constexpr std::string_view FILE_GROUP_PREFIX = "afterhours-file-group/";
inline constexpr std::string_view FILE_GROUP_COMMIT =
    "afterhours-file-group-commit\n";

AH_DEF std::mutex &file_group_mutex() {
  static std::mutex mutex;
  return mutex;
}

AH_DEF FileGroupStageHook &file_group_stage_hook() {
  static FileGroupStageHook hook;
  return hook;
}

AH_DEF void file_group_notify(FileGroupStage stage,
                              std::size_t index = static_cast<std::size_t>(-1)) {
  if (const auto &hook = file_group_stage_hook(); hook)
    hook(stage, index);
}

// Absolute at write time, so recovery finds the same files even when the
// next process starts somewhere else. Lexical only: resolving symlinks
// would change which file a member names, since the atomic rename
// replaces a symlink rather than following it.
AH_DEF std::optional<fs::path> file_group_normalize(const fs::path &path) {
  if (path.empty())
    return std::nullopt;
  std::error_code ec;
  const fs::path normal = fs::absolute(path, ec).lexically_normal();
  if (ec || !normal.has_filename())
    return std::nullopt;
  return normal;
}

AH_DEF bool file_group_same_path(const fs::path &a, const fs::path &b) {
  if (a == b)
    return true;
  std::error_code ec;
  return fs::equivalent(a, b, ec);
}

AH_DEF std::string file_group_validate(const fs::path &journal,
                                       const std::vector<FileGroupWrite> &group) {
  if (group.empty())
    return "a file group needs at least one member";
  for (std::size_t i = 0; i < group.size(); i++) {
    if (file_group_same_path(journal, group[i].path))
      return group[i].path.string() + " is the journal itself";
    for (std::size_t j = 0; j < i; j++)
      if (file_group_same_path(group[j].path, group[i].path))
        return group[i].path.string() + " appears twice in one group";
  }
  return {};
}

AH_DEF fs::path file_group_parent(const fs::path &path) {
  const fs::path parent = path.parent_path();
  return parent.empty() ? fs::path(".") : parent;
}

AH_DEF std::string file_group_sync_dir(const fs::path &dir) {
#ifdef __EMSCRIPTEN__
  // The save directories live in memory and this code doesn't own any
  // persistent mount's sync, so fsync here would prove nothing.
  (void)dir;
  return {};
#else
  return file_io::detail::sync_dir(dir);
#endif
}

// A directory created for a first save needs its own entry synced, not
// just its contents. Otherwise a power loss can drop the whole directory
// after the journal that explained it has already been retired.
AH_DEF std::string file_group_ensure_parent(const fs::path &path) {
  const fs::path dir = file_group_parent(path);
  std::error_code ec;
  if (fs::is_directory(dir, ec))
    return {};
  std::vector<fs::path> missing;
  fs::path at = dir;
  while (true) {
    ec.clear();
    if (at.empty() || fs::exists(at, ec))
      break;
    missing.push_back(at);
    if (at.parent_path() == at)
      break;
    at = at.parent_path();
  }
  ec.clear();
  fs::create_directories(dir, ec);
  if (!fs::is_directory(dir, ec))
    return "cannot create " + dir.string() +
           (ec ? ": " + ec.message() : "");
  for (const auto &created : missing)
    if (const std::string why =
            file_group_sync_dir(file_group_parent(created));
        !why.empty())
      return "cannot sync " + file_group_parent(created).string() + ": " +
             why;
  return {};
}

// Corruption detection, not tamper evidence. Any changed byte changes the
// result, which is all the journal needs from it.
AH_DEF std::uint64_t file_group_checksum(std::string_view bytes) {
  std::uint64_t hash = 14695981039346656037ull; // FNV-1a 64
  for (const char c : bytes) {
    hash ^= static_cast<unsigned char>(c);
    hash *= 1099511628211ull;
  }
  return hash;
}

AH_DEF void file_group_append_u64(std::string &out, std::uint64_t value) {
  for (int i = 0; i < 8; i++)
    out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
}

AH_DEF std::optional<std::uint64_t>
file_group_read_u64(std::string_view bytes, std::size_t &pos,
                    std::size_t end) {
  if (pos > end || end - pos < 8)
    return std::nullopt;
  std::uint64_t value = 0;
  for (int i = 0; i < 8; i++)
    value |= static_cast<std::uint64_t>(
                 static_cast<unsigned char>(bytes[pos + i]))
             << (8 * i);
  pos += 8;
  return value;
}

AH_DEF std::optional<std::string_view>
file_group_read_field(std::string_view bytes, std::size_t &pos,
                      std::size_t end) {
  const auto length = file_group_read_u64(bytes, pos, end);
  if (!length || *length > end - pos)
    return std::nullopt;
  const std::string_view field =
      bytes.substr(pos, static_cast<std::size_t>(*length));
  pos += static_cast<std::size_t>(*length);
  return field;
}

// afterhours-file-group/1\n, member count, then a length-prefixed UTF-8
// path and contents for each member, then the commit marker and a checksum
// over everything before it. Paths travel as UTF-8 because string() would
// lose them through the ANSI code page on Windows.
AH_DEF std::string file_group_encode(const std::vector<FileGroupWrite> &group) {
  std::string out = std::string(FILE_GROUP_PREFIX) + "1\n";
  std::size_t total = out.size() + FILE_GROUP_COMMIT.size() + 16;
  for (const auto &write : group)
    total += write.path.u8string().size() + write.content.size() + 16;
  out.reserve(total);
  file_group_append_u64(out, group.size());
  for (const auto &write : group) {
    const std::u8string path = write.path.u8string();
    file_group_append_u64(out, path.size());
    out.append(reinterpret_cast<const char *>(path.data()), path.size());
    file_group_append_u64(out, write.content.size());
    out.append(write.content);
  }
  out.append(FILE_GROUP_COMMIT);
  const std::uint64_t checksum = file_group_checksum(out);
  file_group_append_u64(out, checksum);
  return out;
}

struct FileGroupJournal {
  FileGroupRecovery error = FileGroupRecovery::Clean; // Clean means valid
  std::string why;
  std::vector<FileGroupWrite> writes;
};

AH_DEF FileGroupJournal file_group_decode(const fs::path &journal,
                                          std::string_view bytes) {
  FileGroupJournal result;
  auto refuse = [&](FileGroupRecovery error, std::string why) {
    result.error = error;
    result.why = std::move(why);
    result.writes.clear();
    return result;
  };
  if (!bytes.starts_with(FILE_GROUP_PREFIX))
    return refuse(FileGroupRecovery::Corrupt, "not a file group journal");
  // The version comes before the checksum check on purpose: a journal
  // from a newer library won't validate under this one's rules, and
  // calling it corrupt would be a lie about the player's save.
  const std::size_t newline = bytes.find('\n');
  if (newline == std::string_view::npos)
    return refuse(FileGroupRecovery::Corrupt, "the header is truncated");
  const std::string_view version =
      bytes.substr(FILE_GROUP_PREFIX.size(),
                   newline - FILE_GROUP_PREFIX.size());
  if (version != "1") {
    const bool numeric =
        !version.empty() &&
        version.find_first_not_of("0123456789") == std::string_view::npos;
    return refuse(numeric ? FileGroupRecovery::Unsupported
                          : FileGroupRecovery::Corrupt,
                  "journal version " + std::string(version) +
                      " isn't one this library can replay");
  }

  const std::size_t trailer = FILE_GROUP_COMMIT.size() + 8;
  if (bytes.size() < newline + 1 + trailer)
    return refuse(FileGroupRecovery::Corrupt, "the journal is truncated");
  const std::size_t entries_end = bytes.size() - trailer;
  if (bytes.substr(entries_end, FILE_GROUP_COMMIT.size()) !=
      FILE_GROUP_COMMIT)
    return refuse(FileGroupRecovery::Corrupt,
                  "the journal has no commit marker where one belongs");
  std::size_t at = bytes.size() - 8;
  const auto stored = file_group_read_u64(bytes, at, bytes.size());
  if (!stored ||
      *stored != file_group_checksum(bytes.substr(0, bytes.size() - 8)))
    return refuse(FileGroupRecovery::Corrupt, "the checksum doesn't match");

  std::size_t pos = newline + 1;
  const auto count = file_group_read_u64(bytes, pos, entries_end);
  if (!count || *count == 0 || *count > (entries_end - pos) / 16)
    return refuse(FileGroupRecovery::Corrupt,
                  "the member count doesn't fit the journal");
  result.writes.reserve(static_cast<std::size_t>(*count));
  for (std::uint64_t i = 0; i < *count; i++) {
    const auto path = file_group_read_field(bytes, pos, entries_end);
    const auto content = file_group_read_field(bytes, pos, entries_end);
    if (!path || !content || path->empty())
      return refuse(FileGroupRecovery::Corrupt,
                    "a member doesn't fit the journal");
    std::u8string utf8;
    utf8.assign(reinterpret_cast<const char8_t *>(path->data()),
                path->size());
    const fs::path named(utf8);
    if (!named.is_absolute())
      return refuse(FileGroupRecovery::Corrupt,
                    "a member path isn't absolute");
    const auto normal = file_group_normalize(named);
    if (!normal)
      return refuse(FileGroupRecovery::Corrupt,
                    "a member path isn't usable");
    result.writes.push_back({*normal, std::string(*content)});
  }
  if (pos != entries_end)
    return refuse(FileGroupRecovery::Corrupt,
                  "bytes remain after the last member");
  if (std::string why = file_group_validate(journal, result.writes);
      !why.empty())
    return refuse(FileGroupRecovery::Corrupt, std::move(why));
  return result;
}

// Shared by the writer and recovery, which is what makes replay the same
// operation rather than a second implementation of it. Any failure keeps
// the journal, since the members on disk may already be a mixture.
AH_DEF bool file_group_apply(const fs::path &journal,
                             const std::vector<FileGroupWrite> &group) {
  for (std::size_t i = 0; i < group.size(); i++) {
    if (!file_io::write_string_atomic(group[i].path, group[i].content)) {
      log_warn("file group: {} couldn't be written, so the journal at {} "
               "stays for recovery",
               group[i].path.string(), journal.string());
      return false;
    }
    file_group_notify(FileGroupStage::TargetApplied, i);
  }
  std::vector<fs::path> dirs;
  for (const auto &write : group) {
    const fs::path dir = file_group_parent(write.path);
    if (std::find(dirs.begin(), dirs.end(), dir) == dirs.end())
      dirs.push_back(dir);
  }
  for (const auto &dir : dirs) {
    if (const std::string why = file_group_sync_dir(dir); !why.empty()) {
      log_warn("file group: {} isn't durable ({}), so the journal at {} "
               "stays for recovery",
               dir.string(), why, journal.string());
      return false;
    }
  }
  file_group_notify(FileGroupStage::TargetsSynced);

  std::error_code ec;
  fs::remove(journal, ec);
  if (ec) {
    log_warn("file group: the journal at {} couldn't be retired: {}",
             journal.string(), ec.message());
    return false;
  }
  file_group_notify(FileGroupStage::JournalRemoved);
  // Not a failure: the members are durable, and a journal a power loss
  // brings back replays those same contents.
  if (const std::string why = file_group_sync_dir(file_group_parent(journal));
      !why.empty())
    log_warn("file group: retired {} but couldn't sync its directory: {}",
             journal.string(), why);
  return true;
}

AH_DEF FileGroupRecovery recover_file_group_locked(const fs::path &journal) {
  std::error_code ec;
  const bool present = fs::exists(journal, ec);
  if (ec) {
    log_warn("recover_file_group: can't tell whether {} exists: {}",
             journal.string(), ec.message());
    return FileGroupRecovery::Failed;
  }
  if (!present) {
    ec.clear();
    if (fs::is_symlink(journal, ec)) {
      log_warn("recover_file_group: {} is a dangling link, not a journal",
               journal.string());
      return FileGroupRecovery::Corrupt;
    }
    return FileGroupRecovery::Clean;
  }
  if (!fs::is_regular_file(journal, ec)) {
    log_warn("recover_file_group: {} isn't a regular file",
             journal.string());
    return FileGroupRecovery::Corrupt;
  }

  // Straight from disk, never through the virtual-file callbacks. An asset
  // pack shouldn't be able to invent a pending save or hide a real one.
  std::ifstream in(journal, std::ios::binary);
  if (!in) {
    log_warn("recover_file_group: {} couldn't be opened", journal.string());
    return FileGroupRecovery::Failed;
  }
  const std::string bytes((std::istreambuf_iterator<char>(in)),
                          std::istreambuf_iterator<char>());
  if (in.bad()) {
    log_warn("recover_file_group: reading {} failed", journal.string());
    return FileGroupRecovery::Failed;
  }

  // The whole journal validates before any member moves, so a damaged one
  // can't half-apply itself on the way to being refused.
  const FileGroupJournal decoded = file_group_decode(journal, bytes);
  if (decoded.error != FileGroupRecovery::Clean) {
    log_warn("recover_file_group: {} can't be replayed ({}), so nothing "
             "was touched",
             journal.string(), decoded.why);
    return decoded.error;
  }
  if (const std::string why =
          file_group_sync_dir(file_group_parent(journal));
      !why.empty()) {
    log_warn("recover_file_group: {} isn't durable ({}), so no member was "
             "touched",
             journal.string(), why);
    return FileGroupRecovery::Failed;
  }
  for (const auto &write : decoded.writes) {
    if (const std::string why = file_group_ensure_parent(write.path);
        !why.empty()) {
      log_warn("recover_file_group: {}", why);
      return FileGroupRecovery::Failed;
    }
  }
  return file_group_apply(journal, decoded.writes)
             ? FileGroupRecovery::Recovered
             : FileGroupRecovery::Failed;
}

} // namespace files_detail

AH_DEF bool files::path_within_root(const fs::path &base, const fs::path &p) {
  auto b = base.begin();
  auto it = p.begin();
  for (; b != base.end(); ++b, ++it)
    if (it == p.end() || *it != *b)
      return false;
  return true;
}

AH_DEF std::optional<fs::path> files::resolve_confined(const fs::path &root,
                                                const fs::path &relative) {
  if (relative.is_absolute() || relative.has_root_name())
    return std::nullopt;
  std::error_code ec;
  const fs::path base = fs::weakly_canonical(fs::absolute(root, ec), ec);
  if (ec)
    return std::nullopt;
  fs::path cur = base;
  for (const auto &part : relative) {
    const std::string name = part.string();
    if (name.empty() || name == ".")
      continue;
    if (name == "..") {
      if (cur == base)
        return std::nullopt;
      cur = cur.parent_path();
      continue;
    }
    cur /= part;
    ec.clear();
    if (fs::is_symlink(cur, ec)) {
      const fs::path target = fs::canonical(cur, ec);
      if (ec || !path_within_root(base, target))
        return std::nullopt;
      cur = target;
    }
  }
  return cur;
}

AH_DEF bool files::file_exists(const fs::path &path) {
  if (auto &cb = load_data_callback(); cb && cb(path))
    return true;
  if (auto &cb = load_text_callback(); cb && cb(path))
    return true;
  std::error_code ec;
  return fs::is_regular_file(path, ec);
}

AH_DEF void files::set_file_group_stage_hook(FileGroupStageHook hook) {
  files_detail::file_group_stage_hook() = std::move(hook);
}

AH_DEF bool files::write_file_group(const fs::path &journal_path,
                             const std::vector<FileGroupWrite> &writes) {
  using namespace files_detail;
  std::lock_guard<std::mutex> lock(file_group_mutex());
  const auto journal = file_group_normalize(journal_path);
  if (!journal) {
    log_warn("write_file_group: {} is not a usable journal path",
             journal_path.string());
    return false;
  }
  std::vector<FileGroupWrite> group;
  group.reserve(writes.size());
  for (const auto &write : writes) {
    const auto path = file_group_normalize(write.path);
    if (!path) {
      log_warn("write_file_group: {} is not a usable member path",
               write.path.string());
      return false;
    }
    group.push_back({*path, write.content});
  }
  if (const std::string why = file_group_validate(*journal, group);
      !why.empty()) {
    log_warn("write_file_group: {}", why);
    return false;
  }

  const FileGroupRecovery pending = recover_file_group_locked(*journal);
  if (pending != FileGroupRecovery::Clean &&
      pending != FileGroupRecovery::Recovered) {
    log_warn("write_file_group: refusing to write over the journal at {}",
             journal->string());
    return false;
  }

  std::error_code ec;
  for (const auto &write : group) {
    if (fs::is_directory(write.path, ec)) {
      log_warn("write_file_group: {} is a directory", write.path.string());
      return false;
    }
    ec.clear();
  }
  if (const std::string why = file_group_ensure_parent(*journal);
      !why.empty()) {
    log_warn("write_file_group: {}", why);
    return false;
  }
  for (const auto &write : group) {
    if (const std::string why = file_group_ensure_parent(write.path);
        !why.empty()) {
      log_warn("write_file_group: {}", why);
      return false;
    }
  }

  file_group_notify(FileGroupStage::BeforeJournal);
  if (!file_io::write_string_atomic(*journal, file_group_encode(group)))
    return false;
  // write_string_atomic only warns when its directory sync fails. The
  // group needs the stronger reading: no member may move until the
  // journal's rename is durable, or a power loss could keep the members
  // and lose the record that explains them.
  if (const std::string why =
          file_group_sync_dir(file_group_parent(*journal));
      !why.empty()) {
    log_warn("write_file_group: journal at {} isn't durable ({}), so no "
             "member was touched",
             journal->string(), why);
    return false;
  }
  file_group_notify(FileGroupStage::JournalCommitted);
  return file_group_apply(*journal, group);
}

AH_DEF files::FileGroupRecovery files::recover_file_group(
    const fs::path &journal_path) {
  using namespace files_detail;
  const auto journal = file_group_normalize(journal_path);
  if (!journal) {
    log_warn("recover_file_group: {} is not a usable journal path",
             journal_path.string());
    return FileGroupRecovery::Failed;
  }
  return recover_file_group_locked(*journal);
}

AH_DEF long files::temp_writer_pid(std::string_view stem) {
  const size_t n_dot = stem.rfind('.');
  if (n_dot == std::string_view::npos || n_dot == 0)
    return 0;
  const size_t pid_dot = stem.rfind('.', n_dot - 1);
  if (pid_dot == std::string_view::npos)
    return 0;
  const std::string_view n_part = stem.substr(n_dot + 1);
  const std::string_view pid_part =
      stem.substr(pid_dot + 1, n_dot - pid_dot - 1);
  unsigned long n = 0;
  long pid = 0;
  const auto n_end = n_part.data() + n_part.size();
  const auto pid_end = pid_part.data() + pid_part.size();
  if (n_part.empty() || std::from_chars(n_part.data(), n_end, n).ptr != n_end)
    return 0;
  if (pid_part.empty() ||
      std::from_chars(pid_part.data(), pid_end, pid).ptr != pid_end)
    return 0;
  return pid;
}

AH_DEF int files::sweep_temp_files(const fs::path &dir) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec))
    return 0;
  int removed = 0;
  for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end;
       it.increment(ec)) {
    if (!it->is_regular_file(ec))
      continue;
    const std::string name = it->path().filename().string();
    if (name.size() <= strlen(TEMP_SUFFIX))
      continue;
    if (name.compare(name.size() - strlen(TEMP_SUFFIX),
                     strlen(TEMP_SUFFIX), TEMP_SUFFIX) != 0)
      continue;
    const long pid =
        temp_writer_pid(name.substr(0, name.size() - strlen(TEMP_SUFFIX)));
    if (pid > 0 && file_io::detail::process_alive(pid))
      continue;
    std::error_code rm;
    if (fs::remove(it->path(), rm))
      removed++;
  }
  if (removed > 0)
    log_info("swept {} leftover temp file(s) from {}", removed, dir.string());
  return removed;
}

} // namespace afterhours

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../config.h"
#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../ecs.h"
#include "../file_drop.h"
#include "file_io.h"

// Compile-time check: ensure files.cpp is compiled in your project
// If you see a linker error about ProvidesResourcePaths constructor,
// make sure to compile vendor/afterhours/src/plugins/files.cpp, or name
// the files group of the optional library, which is that same unit.
#ifndef AFTERHOURS_FILES_CPP_COMPILED
// This will cause a linker error if files.cpp is not compiled
// The error message will guide you to compile the .cpp file
namespace afterhours {
namespace files_plugin_internal {
void _require_files_cpp_compiled();
} // namespace files_plugin_internal
} // namespace afterhours
#endif

namespace afterhours {
namespace fs = std::filesystem;

struct files : developer::Plugin {
  struct ProvidesResourcePaths : BaseComponent {
    std::string game_name;
    std::string root_folder = "resources";
    fs::path resource_folder_path;
    fs::path save_folder_path;
    fs::path config_folder_path;
    fs::path cache_folder_path;

    ProvidesResourcePaths() = default;
    // Constructor implementation in files.cpp to avoid including
    // platform_folders.h in header
    ProvidesResourcePaths(const std::string &game_name,
                          const std::string &root_folder);

    // Inline getters (trivial)
    [[nodiscard]] fs::path get_resource_path(const std::string &group,
                                             const std::string &name) const {
      return resource_folder_path / fs::path(group) / fs::path(name);
    }

    [[nodiscard]] fs::path get_save_path() const { return save_folder_path; }

    [[nodiscard]] fs::path get_config_path() const {
      return config_folder_path;
    }

    [[nodiscard]] fs::path get_cache_path() const { return cache_folder_path; }

    // Implementation in files.cpp
    void for_resources_in_group(
        const std::string &group,
        const std::function<void(std::string, std::string, std::string)> &cb)
        const;

    void for_resources_in_folder(
        const std::string &group, const std::string &folder,
        const std::function<void(std::string, std::string)> &cb) const;

    bool ensure_directory_exists(const fs::path &path);
  };

  struct TestRoots {
    fs::path root;
    fs::path save;
    fs::path config;
    fs::path temp;

    TestRoots();
    ~TestRoots();
    TestRoots(const TestRoots &) = delete;
    TestRoots &operator=(const TestRoots &) = delete;

  private:
    TestRoots *previous = nullptr;
    std::optional<std::pair<fs::path, fs::path>> provider_paths;
  };
  inline static TestRoots *active_test_roots = nullptr;

  static bool maybe_install_e2e_test_roots(int argc, char *argv[]);

  // Non-templated version for PluginCore concept compatibility
  // Note: For actual files functionality, use the overload with game_name.
  static void add_singleton_components(Entity &entity) {
    // Default initialization with empty game name
    add_singleton_components(entity, "", "resources");
  }

  // Implementation in files.cpp
  static void
  add_singleton_components(Entity &entity, const std::string &game_name,
                           const std::string &root_folder = "resources");

  static void enforce_singletons(SystemManager &sm);

  static void register_update_systems(SystemManager &) {}

  // API methods - implementation in files.cpp
  static ProvidesResourcePaths *get_provider();

  static void init(const std::string &game_name,
                   const std::string &root_folder = "resources");

  static fs::path get_resource_path(const std::string &group,
                                    const std::string &name);

  static fs::path get_save_path();

  static fs::path get_config_path();

  static fs::path get_cache_path();

  // Directory containing the running executable, or empty if unknown.
  // Available before init(); empty on Emscripten.
  static fs::path get_executable_dir();

  // The user's Documents folder (~/Documents etc.), or empty on Emscripten.
  // Available before init(); the caller adds its own subfolder.
  static fs::path get_documents_path();

  // Show path in the platform file manager (Finder/Explorer/open folder).
  // False when the path does not exist or the platform is unsupported
  // (Emscripten). Testable seam: reveal_command() builds the invocation
  // without running it, so tests never pop a window.
  static std::optional<std::vector<std::string>>
  reveal_command(const fs::path &path);
  static bool reveal(const fs::path &path);

  static void for_resources_in_group(
      const std::string &group,
      const std::function<void(std::string, std::string, std::string)> &cb);

  static void for_resources_in_folder(
      const std::string &group, const std::string &folder,
      const std::function<void(std::string, std::string)> &cb);

  static bool ensure_directory_exists(const fs::path &path);

  // If a <root_folder>/ dir sits next to the executable (packaged layout),
  // chdir there so cwd-relative "<root_folder>/..." loads resolve. Skipped when
  // cwd already has that folder (dev: run from the repo root). No-op on
  // Emscripten (preload mounts at /<root_folder>).
  static void
  chdir_to_resource_root(const std::string &root_folder = "resources");

  // Suffix for in-progress writes. Distinctive so the sweep never deletes a
  // caller's own .tmp file.
  static constexpr const char *TEMP_SUFFIX = file_io::TEMP_SUFFIX;

  // Plain std::filesystem helpers with no singleton or platform_folders
  // dependency. Reading and atomic writing are the file_io seam below,
  // which is what theme_io (pulled in by ui.h) uses, so no UI consumer
  // links files.cpp for a theme.

  static bool path_within_root(const fs::path &base, const fs::path &p);

  static std::optional<fs::path> resolve_confined(const fs::path &root,
                                                  const fs::path &relative);

  static bool write_string_atomic(const fs::path &path,
                                  std::string_view content) {
    return file_io::write_string_atomic(path, content);
  }

  // Virtual-file seam: registered callbacks serve bytes/text for paths
  // before disk is consulted (asset packs, embedded resources). Return
  // nullopt to fall through to disk. These are file_io's callbacks under
  // the files spelling, so a pack registered here also serves a theme.
  using LoadDataCallback = file_io::LoadDataCallback;
  using LoadTextCallback = file_io::LoadTextCallback;

  static LoadDataCallback &load_data_callback() {
    return file_io::load_data_callback();
  }

  static LoadTextCallback &load_text_callback() {
    return file_io::load_text_callback();
  }

  static void set_load_file_data_callback(LoadDataCallback cb) {
    load_data_callback() = std::move(cb);
  }

  static void set_load_file_text_callback(LoadTextCallback cb) {
    load_text_callback() = std::move(cb);
  }

  static bool file_exists(const fs::path &path);

  static bool directory_exists(const fs::path &path) {
    std::error_code ec;
    return fs::is_directory(path, ec);
  }

  static std::optional<std::vector<std::uint8_t>>
  read_bytes(const fs::path &path) {
    return file_io::read_bytes(path);
  }

  // Whole file, or nullopt if missing/unreadable.
  static std::optional<std::string> read_string(const fs::path &path) {
    return file_io::read_string(path);
  }

  static std::optional<std::vector<std::uint8_t>>
  load_file_data(const fs::path &path) {
    return read_bytes(path);
  }

  static std::optional<std::string> load_file_text(const fs::path &path) {
    return read_string(path);
  }

  static bool save_file_data(const fs::path &path,
                             std::span<const std::uint8_t> bytes) {
    return write_string_atomic(
        path, std::string_view(
                  reinterpret_cast<const char *>(bytes.data()), bytes.size()));
  }

  static bool save_file_text(const fs::path &path, std::string_view text) {
    return write_string_atomic(path, text);
  }

  // A recoverable group of file writes, for saves where several files only
  // make sense together -- a submitted sheet and the progress file that
  // counts it, say. If the files can honestly become one blob,
  // write_string_atomic alone is simpler and cheaper. This exists for when
  // they can't.
  //
  // write_file_group commits before it touches any member. It writes a
  // journal holding every member's full new contents through
  // write_string_atomic, and that rename, followed by a checked directory
  // sync, is the commit point. A commit marker and checksum close the
  // journal so recovery can tell a complete one from a damaged one. Only
  // then does the writer replace the members one at a time, sync their
  // directories, and retire the journal. Because the journal carries whole
  // files rather than deltas, replaying it any number of times lands on the
  // same contents, so a submission can't be counted twice.
  //
  // Call recover_file_group before loading the files, and load them only
  // when it returns Clean or Recovered. Clean means no journal was pending,
  // while Recovered means a group that died partway was finished. Corrupt
  // and Unsupported mean the journal couldn't be trusted: recovery touched
  // nothing and kept the journal byte for byte, because guessing could
  // resurrect a pair that never existed together. Failed means the journal
  // is valid but replay couldn't finish yet, so the pair on disk may still
  // be a mixture and a later recovery can complete it.
  //
  // False from write_file_group doesn't mean the previous files survive.
  // Before the commit they do, untouched, but a failure after it leaves the
  // journal in place for recovery to finish the new group. A pending or
  // damaged journal from an earlier group is never overwritten: a valid one
  // replays first, and a damaged one makes the write refuse.
  //
  // One journal path names one group. Give each save slot its own, keep
  // groups from sharing members, and let one process own a journal at a
  // time; calls serialize within a process, but there's no cross-process
  // lock. Members are whole-file writes only, so deleting a file as part of
  // a group isn't expressible. The journal holds a copy of every member in
  // memory and on disk until the group finishes.
  //
  // The web gets the same protocol and a weaker promise. Nothing here
  // mounts persistent storage, and the default save and config directories
  // live in memory, so a reload loses journal and members alike rather than
  // recovering either. A host that mounts its own persistent filesystem
  // still owns when that filesystem syncs, which this code can't see or
  // wait for. Within a session a failed group recovers as it does natively;
  // across reloads there's no atomicity to claim.
  struct FileGroupWrite {
    fs::path path;
    std::string content; // whole new contents, binary-safe
  };

  enum class FileGroupRecovery { Clean, Recovered, Corrupt, Unsupported, Failed };

  // Boundaries a process can die between, in the order the writer reaches
  // them. Recovery replays from TargetApplied onward.
  enum class FileGroupStage {
    BeforeJournal,
    JournalCommitted,
    TargetApplied, // index names the member just replaced
    TargetsSynced,
    JournalRemoved,
  };

  // Test seam for kill-between-stages coverage, since timing a real kill
  // into these windows isn't reliable. The hook runs synchronously under
  // the group lock, so it must not call write_file_group or
  // recover_file_group itself. The index is meaningful for TargetApplied
  // only. Nothing is installed by default.
  using FileGroupStageHook =
      std::function<void(FileGroupStage, std::size_t)>;
  static void set_file_group_stage_hook(FileGroupStageHook hook);

  static bool write_file_group(const fs::path &journal_path,
                               const std::vector<FileGroupWrite> &writes);

  static FileGroupRecovery recover_file_group(const fs::path &journal_path);

  static bool is_file_dropped() { return file_drop::has_dropped_files(); }
  static std::vector<std::string> load_dropped_files() {
    return file_drop::peek_dropped_files();
  }
  static void unload_dropped_files() { (void)file_drop::take_dropped_files(); }

  static long temp_writer_pid(std::string_view stem);

  // Delete leftover temps under `dir`. init() runs it over the config and save
  // dirs. Never recovers data from them: a half-written and a complete temp are
  // indistinguishable, so promoting one could overwrite good data.
  static int sweep_temp_files(const fs::path &dir);
};

// Compile-time verification that files satisfies the PluginCore concept
static_assert(developer::PluginCore<files>,
              "files must implement the core plugin interface");

struct FilesPlugin {
  std::string game_name{};
  std::string root_folder = "resources";

  void install(PluginContext &ctx) const {
    ctx.ensure_singleton<files::ProvidesResourcePaths>(game_name, root_folder);
  }
};
static_assert(InstallablePlugin<FilesPlugin>);

} // namespace afterhours

#ifndef AH_COMPILED
#include "files_impl.h"
#endif

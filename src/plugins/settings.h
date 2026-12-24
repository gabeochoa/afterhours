#pragma once

#include <filesystem>
#include <fstream>
#include <iterator>
#include <functional>
#include <optional>
#include <vector>
#include <string>

#include "../core/base_component.h"
#include "../ecs.h"
#include "../core/system.h"
#include "../developer.h"
#include "../logging.h"
#include "../type_name.h"
#include "files.h"

// Compile-time check: ensure settings.cpp is compiled in your project
// If you see a linker error, make sure to compile
// vendor/afterhours/src/plugins/settings.cpp. The built-in JSON output also
// requires vendor/afterhours/vendor/yyjson/yyjson.c (compile it as C).
#ifndef AFTERHOURS_SETTINGS_CPP_COMPILED
// This will cause a linker error if settings.cpp is not compiled
// The error message will guide you to compile the .cpp file
namespace afterhours {
namespace settings_plugin_internal {
void _require_settings_cpp_compiled();
} // namespace settings_plugin_internal
} // namespace afterhours
#endif

// Settings serialization format selection
// Define one of:
//   #define AFTERHOURS_SETTINGS_OUTPUT_JSON
//   #define AFTERHOURS_SETTINGS_OUTPUT_BITSERY
//   #define AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING
// Default is JSON if none specified

// JSON library
// - If you want to provide your own JSON type, define JSON_TYPE before
// including
//   this header.
#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON) ||                                \
    (!defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY) &&                           \
     !defined(AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING))
#ifndef JSON_TYPE
#define AFTERHOURS_SETTINGS_BUILTIN_JSON
#include "json.h"
using json = afterhours::Json;
#include "settings_json_preserve.h"
#else
using json = JSON_TYPE;
#endif
#endif

// Bitsery support - games can define AFTER_HOURS_USE_BITSERY and include
// bitsery headers before this file
#if defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
#ifndef AFTER_HOURS_USE_BITSERY
#error                                                                         \
    "AFTER_HOURS_USE_BITSERY must be defined when using bitsery output format"
#endif
#ifndef BITSERY_BITSERY_H
#error                                                                         \
    "Bitsery headers must be included before settings.h when using bitsery output format"
#endif
using BitsBuffer = std::string;
using BitsOutputAdapter = bitsery::OutputBufferAdapter<BitsBuffer>;
using BitsInputAdapter = bitsery::InputBufferAdapter<BitsBuffer>;
#endif

namespace afterhours {
namespace fs = std::filesystem;

struct settings : developer::Plugin {
  // What a settings file turned out to be. Foreign, corrupt and too-new are
  // three different conversations with the person whose file it is, so they
  // are three answers, not one false.
  enum struct FileStatus {
    NotChecked,
    Missing,
    Ours,     // stamped with this identity, a version we can read
    Legacy,   // unmarked, but recognised as ours from before the guard
    Unmarked, // unmarked and unrecognised; refused unless accepted
    Foreign,  // stamped by another app, or missing our required keys
    Corrupt,  // unparseable, not an object, or a malformed stamp
    TooNew,   // ours, written by a newer version than this build reads
  };

  // Opt-in identity for a JSON settings file. Pointing an app at another
  // app's settings.json used to parse it into defaults and then overwrite it
  // on the next save (WM kept a local refusal policy for exactly this).
  // With a guard, saves stamp `_afterhours_settings`, loads classify before
  // from_json sees anything, and a save over a foreign, corrupt or too-new
  // file is refused rather than completing the damage.
  struct SchemaGuard {
    std::string identity; // e.g. "wm_afterhours"; stable across renames
    int version = 1;
    // Keys an unmarked file must all carry to be recognised as a legacy
    // file of ours. Empty means unmarked files are not recognised by shape.
    std::vector<std::string> legacy_required_keys;
    // Adopt any unmarked object as legacy. For an app whose old files have
    // no stable keys; the first save stamps them.
    bool accept_unmarked = false;
  };

  // Template-based settings component for game-specific data
  // SettingsData must have serialization methods based on selected format:
  //   Default (raw_string):
  //     - std::string to_string() const method
  //     - static SettingsData from_string(const std::string&) method
  //   JSON (if AFTERHOURS_SETTINGS_OUTPUT_JSON defined):
  //     - json to_json() const method
  //     - static SettingsData from_json(const json&) method
  //   Bitsery (if AFTERHOURS_SETTINGS_OUTPUT_BITSERY defined):
  //     - Must be serializable with
  //     bitsery::quickSerialization/quickDeserialization
  template <typename SettingsData> struct ProvidesSettings : BaseComponent {
    SettingsData data;
    std::string settings_file;
    std::string raw_settings_text;
    std::optional<SchemaGuard> schema_guard;
    FileStatus file_status = FileStatus::NotChecked;
    // The stamp's version when the last load found one; 0 for legacy.
    int loaded_version = 0;
    std::vector<std::function<void(const SettingsData &)>> on_change_callbacks;

    ProvidesSettings() = default;
    ProvidesSettings(const SettingsData &default_data, const std::string &file)
        : data(default_data), settings_file(file) {}

    void trigger_callbacks() {
      for (const auto &callback : on_change_callbacks) {
        if (callback) {
          callback(data);
        }
      }
    }
  };

  // Root directory settings files resolve against. Code can override it
  // (portable installs, tests, a user-chosen location); without an override
  // it is the files plugin's save path, or the cwd when that plugin is absent.
  inline static fs::path path_override_;
  static void set_path_override(const fs::path &path) { path_override_ = path; }
  static void clear_path_override() { path_override_.clear(); }
  static fs::path root_path() {
    if (!path_override_.empty()) return path_override_;
    auto *files_provider =
        EntityHelper::get_singleton_cmp<files::ProvidesResourcePaths>();
    return files_provider ? files_provider->get_save_path()
                          : fs::current_path();
  }
  template <typename SettingsData>
  static fs::path resolve_path(const ProvidesSettings<SettingsData> *provider) {
    return root_path() / fs::path(provider->settings_file);
  }

  // A guard on a format with no stamp defined refuses rather than pretending.
  template <typename SettingsData>
  static bool guard_unsupported(ProvidesSettings<SettingsData> *provider,
                                const char *format) {
    if (!provider->schema_guard)
      return false;
    log_error("settings schema guard has no {} stamp; refusing", format);
    return true;
  }

  // Helper functions for loading/saving
#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON) || \
    (!defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY) && \
     !defined(AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING))
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
  static constexpr const char *kStampKey = "_afterhours_settings";

  static FileStatus classify_json(const SchemaGuard &guard, const json &j,
                                  int *found_version = nullptr) {
    if (!j.is_object())
      return FileStatus::Corrupt;
    if (j.contains(kStampKey)) {
      const json stamp = j[kStampKey];
      if (!stamp.is_object() || !stamp.contains("identity") ||
          !stamp["identity"].is_string() || !stamp.contains("version") ||
          !stamp["version"].is_number_integer())
        return FileStatus::Corrupt;
      if (stamp["identity"].get<std::string>() != guard.identity)
        return FileStatus::Foreign;
      const int version = stamp["version"].get<int>();
      if (found_version)
        *found_version = version;
      if (version < 1)
        return FileStatus::Corrupt;
      return version > guard.version ? FileStatus::TooNew : FileStatus::Ours;
    }
    if (!guard.legacy_required_keys.empty()) {
      for (const std::string &key : guard.legacy_required_keys)
        if (!j.contains(key))
          return FileStatus::Foreign;
      return FileStatus::Legacy;
    }
    return guard.accept_unmarked ? FileStatus::Legacy : FileStatus::Unmarked;
  }

  static bool guard_refuses(FileStatus status) {
    return status == FileStatus::Foreign || status == FileStatus::Corrupt ||
           status == FileStatus::TooNew || status == FileStatus::Unmarked;
  }

  static const char *file_status_name(FileStatus status) {
    switch (status) {
    case FileStatus::NotChecked: return "not checked";
    case FileStatus::Missing: return "missing";
    case FileStatus::Ours: return "ours";
    case FileStatus::Legacy: return "legacy";
    case FileStatus::Unmarked: return "unmarked";
    case FileStatus::Foreign: return "foreign";
    case FileStatus::Corrupt: return "corrupt";
    case FileStatus::TooNew: return "too new";
    }
    return "unknown";
  }
#endif

  template <typename SettingsData>
  static bool load_from_json(ProvidesSettings<SettingsData> *provider,
                             const fs::path &settings_path) {
    json j;
    try {
      std::ifstream ifs(settings_path);
      if (!ifs.is_open()) {
        provider->file_status = FileStatus::Missing;
        log_warn("Failed to open settings file: {}",
                 settings_path.string().c_str());
        return false;
      }
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
      std::string raw((std::istreambuf_iterator<char>(ifs)),
                      std::istreambuf_iterator<char>());
      ifs.close();
      j = settings_preserve::parse_tolerant(raw);
      if (provider->schema_guard) {
        int found_version = 0;
        provider->file_status = classify_json(*provider->schema_guard, j,
                                              &found_version);
        provider->loaded_version = found_version;
        if (guard_refuses(provider->file_status)) {
          // Data and raw text stay untouched, so nothing downstream can
          // splice our settings into somebody else's file either.
          log_error("Refusing {} settings file {} (identity '{}')",
                    file_status_name(provider->file_status),
                    settings_path.string().c_str(),
                    provider->schema_guard->identity);
          return false;
        }
      }
      provider->raw_settings_text = raw;
#else
      if (provider->schema_guard) {
        log_error("settings schema guard needs the built-in JSON; a custom "
                  "JSON_TYPE has no classify path here");
        return false;
      }
      ifs >> j;
      ifs.close();
#endif
      provider->data = SettingsData::from_json(j);
      log_info("{} loaded from JSON: {}", type_name<SettingsData>(),
               settings_path.string().c_str());
      return true;
    } catch (const std::exception &e) {
      if (provider->file_status != FileStatus::Missing)
        provider->file_status = FileStatus::Corrupt;
      log_error("Failed to parse settings JSON: {}", e.what());
      return false;
    }
  }
#endif

#if defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
  template <typename SettingsData>
  static bool load_from_bitsery(ProvidesSettings<SettingsData> *provider,
                                const fs::path &settings_path) {
    try {
      if (guard_unsupported(provider, "bitsery")) return false;
      std::ifstream ifs(settings_path);
      if (!ifs.is_open()) {
        log_warn("Failed to open settings file: {}",
                 settings_path.string().c_str());
        return false;
      }
      std::string buf_str((std::istreambuf_iterator<char>(ifs)),
                          std::istreambuf_iterator<char>());
      ifs.close();
      bitsery::quickDeserialization<BitsInputAdapter>(
          {buf_str.begin(), buf_str.size()}, provider->data);
      log_info("{} loaded from bitsery: {}", type_name<SettingsData>(),
               settings_path.string().c_str());
      return true;
    } catch (const std::exception &e) {
      log_error("Failed to parse settings bitsery: {}", e.what());
      return false;
    }
  }
#endif

  // Raw string format (default) - always available
  template <typename SettingsData>
  static bool load_from_raw_string(ProvidesSettings<SettingsData> *provider,
                                   const fs::path &settings_path) {
    try {
      if (guard_unsupported(provider, "raw-string")) return false;
      std::ifstream ifs(settings_path);
      if (!ifs.is_open()) {
        log_warn("Failed to open settings file: {}",
                 settings_path.string().c_str());
        return false;
      }
      std::string content((std::istreambuf_iterator<char>(ifs)),
                          std::istreambuf_iterator<char>());
      ifs.close();
      provider->data = SettingsData::from_string(content);
      log_info("{} loaded from raw string: {}", type_name<SettingsData>(),
               settings_path.string().c_str());
      return true;
    } catch (const std::exception &e) {
      log_error("Failed to parse settings from raw string: {}", e.what());
      return false;
    }
  }

#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON) || \
    (!defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY) && \
     !defined(AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING))
  template <typename SettingsData>
  static bool save_to_json(ProvidesSettings<SettingsData> *provider,
                           const fs::path &settings_path) {
    try {
      json j = provider->data.to_json();
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
      if (provider->schema_guard) {
        // Re-read what is actually there. A refused load is only half the
        // guard: the save that follows it is the one that destroys the file,
        // and the file may also have appeared since the load.
        std::ifstream existing(settings_path);
        if (existing.is_open()) {
          const std::string raw((std::istreambuf_iterator<char>(existing)),
                                std::istreambuf_iterator<char>());
          FileStatus status;
          try {
            status = classify_json(*provider->schema_guard,
                                   settings_preserve::parse_tolerant(raw));
          } catch (...) {
            status = FileStatus::Corrupt;
          }
          provider->file_status = status;
          if (guard_refuses(status)) {
            log_error("Refusing to overwrite {} settings file {} (identity "
                      "'{}')",
                      file_status_name(status),
                      settings_path.string().c_str(),
                      provider->schema_guard->identity);
            return false;
          }
        } else {
          provider->file_status = FileStatus::Missing;
        }
        if (!j.is_object()) {
          log_error("settings schema guard needs to_json() to return an "
                    "object to stamp");
          return false;
        }
        j[kStampKey] = json{{"identity", provider->schema_guard->identity},
                            {"version", provider->schema_guard->version}};
      }
#else
      if (provider->schema_guard) {
        log_error("settings schema guard needs the built-in JSON; a custom "
                  "JSON_TYPE has no classify path here");
        return false;
      }
#endif
      std::string content = j.dump(2);
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
      if (!provider->raw_settings_text.empty()) {
        auto spliced = settings_preserve::splice(provider->raw_settings_text, j);
        if (!spliced.empty()) content = spliced;
      }
#endif
      if (!files::write_string_atomic(settings_path, content)) return false;
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
      provider->raw_settings_text = content;
#endif
      log_info("{} saved to JSON: {}", type_name<SettingsData>(),
               settings_path.string().c_str());
      return true;
    } catch (const std::exception &e) {
      log_error("Failed to serialize settings to JSON: {}", e.what());
      return false;
    }
  }
#endif

#if defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
  template <typename SettingsData>
  static bool save_to_bitsery(ProvidesSettings<SettingsData> *provider,
                              const fs::path &settings_path) {
    try {
      if (guard_unsupported(provider, "bitsery")) return false;
      BitsBuffer buffer;
      bitsery::quickSerialization<BitsOutputAdapter>(buffer, provider->data);
      if (!files::write_string_atomic(settings_path, buffer)) return false;
      log_info("{} saved to bitsery: {}", type_name<SettingsData>(),
               settings_path.string().c_str());
      return true;
    } catch (const std::exception &e) {
      log_error("Failed to serialize settings with bitsery: {}", e.what());
      return false;
    }
  }
#endif

  // Raw string format (default) - always available
  template <typename SettingsData>
  static bool save_to_raw_string(ProvidesSettings<SettingsData> *provider,
                                 const fs::path &settings_path) {
    try {
      if (guard_unsupported(provider, "raw-string")) return false;
      std::string content = provider->data.to_string();
      if (!files::write_string_atomic(settings_path, content)) return false;
      log_info("{} saved to raw string: {}", type_name<SettingsData>(),
               settings_path.string().c_str());
      return true;
    } catch (const std::exception &e) {
      log_error("Failed to serialize settings to raw string: {}", e.what());
      return false;
    }
  }

  // System to load settings on startup
  template <typename SettingsData>
  struct SettingsLoadSystem : System<ProvidesSettings<SettingsData>> {
    virtual void once(float) override {
      auto *provider =
          EntityHelper::get_singleton_cmp<ProvidesSettings<SettingsData>>();
      if (!provider) {
        return;
      }

      if (provider->settings_file.empty()) {
        return;
      }

      const fs::path settings_path = resolve_path<SettingsData>(provider);

      std::ifstream ifs(settings_path);
      if (!ifs.is_open()) {
        log_warn("Failed to find settings file: {}",
                 settings_path.string().c_str());
        return;
      }

      log_trace("Reading settings file: {}", settings_path.string().c_str());

#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON)
      load_from_json(provider, settings_path);
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
      load_from_bitsery(provider, settings_path);
#else
      // Default: raw_string
      load_from_raw_string(provider, settings_path);
#endif
    }
  };

  // System to save settings on change
  template <typename SettingsData>
  struct SettingsSaveSystem : System<ProvidesSettings<SettingsData>> {
    virtual void once(float) override {
      auto *provider =
          EntityHelper::get_singleton_cmp<ProvidesSettings<SettingsData>>();
      if (!provider) {
        return;
      }

      if (provider->settings_file.empty()) {
        return;
      }

      // Only save if data has changed (this is a simple implementation)
      // Games can call save() explicitly when needed
    }
  };

  // Non-templated versions for PluginCore concept compatibility
  // Note: For actual settings functionality, use the templated versions.
  static void add_singleton_components(Entity &) {}
  static void enforce_singletons(SystemManager &) {}
  static void register_update_systems(SystemManager &) {}

  template <typename SettingsData>
  static void add_singleton_components(Entity &entity,
                                       const SettingsData &default_data,
                                       const std::string &settings_file) {
    entity.addComponent<ProvidesSettings<SettingsData>>(default_data,
                                                        settings_file);
    EntityHelper::registerSingleton<ProvidesSettings<SettingsData>>(entity);
  }

  template <typename SettingsData>
  static void enforce_singletons(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<
            developer::EnforceSingleton<ProvidesSettings<SettingsData>>>());
  }

  template <typename SettingsData>
  static void register_update_systems(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<SettingsLoadSystem<SettingsData>>());
    sm.register_update_system(
        std::make_unique<SettingsSaveSystem<SettingsData>>());
  }

  // API methods
  template <typename SettingsData>
  static ProvidesSettings<SettingsData> *get_provider() {
    return EntityHelper::get_singleton_cmp<ProvidesSettings<SettingsData>>();
  }

  template <typename SettingsData>
  static void init(const std::string & /* game_name */,
                   const std::string &settings_file) {
    // Check if already initialized by checking singleton map directly
    if (EntityHelper::get_default_collection()
            .has_singleton<ProvidesSettings<SettingsData>>()) {
      log_warn("Settings plugin already initialized");
      return;
    }

    // Create singleton entity with default-constructed settings data
    Entity &entity = EntityHelper::createPermanentEntity();
    SettingsData default_data;
    add_singleton_components<SettingsData>(entity, default_data, settings_file);
    EntityHelper::merge_entity_arrays();
  }

  template <typename SettingsData> static SettingsData &get_data() {
    auto *provider = get_provider<SettingsData>();
    if (!provider) {
      log_error("Settings plugin not initialized. Call "
                "settings::init<SettingsData>() "
                "first.");
      static SettingsData fallback;
      return fallback;
    }
    return provider->data;
  }

  template <typename SettingsData> static const SettingsData &get_data_const() {
    auto *provider = get_provider<SettingsData>();
    if (!provider) {
      log_error("Settings plugin not initialized. Call "
                "settings::init<SettingsData>() "
                "first.");
      static SettingsData fallback;
      return fallback;
    }
    return provider->data;
  }

  template <typename SettingsData>
  static void
  register_on_change(std::function<void(const SettingsData &)> callback) {
    auto *provider = get_provider<SettingsData>();
    if (!provider) {
      log_error("Settings plugin not initialized. Call "
                "settings::init<SettingsData>() "
                "first.");
      return;
    }
    provider->on_change_callbacks.push_back(callback);
  }

  template <typename SettingsData>
  static void set_schema_guard(SchemaGuard guard) {
    if (auto *provider = get_provider<SettingsData>())
      provider->schema_guard = std::move(guard);
  }

  template <typename SettingsData> static bool load() {
    auto *provider = get_provider<SettingsData>();
    if (!provider) {
      log_error("Settings plugin not initialized. Call "
                "settings::init<SettingsData>() "
                "first.");
      return false;
    }

    if (provider->settings_file.empty()) {
      log_warn("Settings file not specified");
      return false;
    }

    const fs::path settings_path = resolve_path<SettingsData>(provider);

    std::ifstream ifs(settings_path);
    if (!ifs.is_open()) {
      log_warn("Failed to find settings file: {}",
               settings_path.string().c_str());
      return false;
    }

    log_trace("Reading settings file: {}", settings_path.string().c_str());

#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON)
    return load_from_json(provider, settings_path);
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
    return load_from_bitsery(provider, settings_path);
#else
    // Default: raw_string
    return load_from_raw_string(provider, settings_path);
#endif
  }

  template <typename SettingsData> static bool save() {
    auto *provider = get_provider<SettingsData>();
    if (!provider) {
      log_error("Settings plugin not initialized. Call "
                "settings::init<SettingsData>() "
                "first.");
      return false;
    }

    if (provider->settings_file.empty()) {
      log_warn("Settings file not specified");
      return false;
    }

    const fs::path settings_path = resolve_path<SettingsData>(provider);
    std::error_code ec;
    fs::create_directories(settings_path.parent_path(), ec);

#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON)
    return save_to_json(provider, settings_path);
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
    return save_to_bitsery(provider, settings_path);
#else
    // Default: raw_string
    return save_to_raw_string(provider, settings_path);
#endif
  }

  static fs::path get_save_path() { return root_path(); }
};

// Compile-time verification that settings satisfies the PluginCore concept
static_assert(developer::PluginCore<settings>,
              "settings must implement the core plugin interface");

template <typename GameSettings> struct SettingsPlugin {
  GameSettings data{};
  std::string file{};
  std::optional<settings::SchemaGuard> schema_guard{};

  void install(PluginContext &ctx) const {
    ctx.ensure_singleton<settings::ProvidesSettings<GameSettings>>(data, file);
    if (schema_guard)
      settings::set_schema_guard<GameSettings>(*schema_guard);
    ctx.add_system(Stage::Update,
                   std::make_unique<settings::SettingsLoadSystem<GameSettings>>());
    ctx.add_system(Stage::Update,
                   std::make_unique<settings::SettingsSaveSystem<GameSettings>>());
  }
};

} // namespace afterhours

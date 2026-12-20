#pragma once

#include <filesystem>
#include <fstream>
#include <iterator>
#include <functional>
#include <string>

#include "../core/base_component.h"
#include "../ecs.h"
#include "../core/system.h"
#include "../developer.h"
#include "../function_ref.h"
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

namespace settings_detail {

// Opening, reading, writing atomically, and reporting what happened do not
// depend on a game's settings type, and they were repeated for every type
// in every format. The type arrives as a borrowed serialize or apply, and
// the words each format has always logged arrive as arguments, so the log
// lines are byte for byte the ones a game already greps for. The callbacks
// are borrowed for one synchronous call; on_change callbacks are stored
// and stay std::function.
inline std::string read_all(std::ifstream &ifs) {
  return std::string((std::istreambuf_iterator<char>(ifs)),
                     std::istreambuf_iterator<char>());
}

inline void not_initialized() {
  log_error("Settings plugin not initialized. Call "
            "settings::init<SettingsData>() "
            "first.");
}

inline bool load_file_core(const fs::path &settings_path,
                           std::string_view type, std::string_view loaded,
                           std::string_view parse_error,
                           FunctionRef<void(std::ifstream &)> apply) {
  try {
    std::ifstream ifs(settings_path);
    if (!ifs.is_open()) {
      log_warn("Failed to open settings file: {}",
               settings_path.string().c_str());
      return false;
    }
    apply(ifs);
    log_info("{} {}: {}", type, loaded, settings_path.string().c_str());
    return true;
  } catch (const std::exception &e) {
    log_error("{}: {}", parse_error, e.what());
    return false;
  }
}

inline bool save_file_core(
    const fs::path &settings_path, std::string_view type,
    std::string_view saved, std::string_view serialize_error,
    FunctionRef<std::string()> serialize,
    FunctionRef<void(const std::string &)> committed = {}) {
  try {
    const std::string content = serialize();
    if (!files::write_string_atomic(settings_path, content)) return false;
    if (committed) committed(content);
    log_info("{} {}: {}", type, saved, settings_path.string().c_str());
    return true;
  } catch (const std::exception &e) {
    log_error("{}: {}", serialize_error, e.what());
    return false;
  }
}

} // namespace settings_detail

struct settings : developer::Plugin {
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
  static fs::path resolve_path(const std::string &settings_file) {
    return root_path() / fs::path(settings_file);
  }

  template <typename SettingsData>
  static fs::path resolve_path(const ProvidesSettings<SettingsData> *provider) {
    return resolve_path(provider->settings_file);
  }

  // Finding the file a load will read, and making the directory a save
  // will write into. The startup system is quiet about an unnamed file
  // and an explicit load is not, which is the only difference between
  // them and the reason for the bool.
  static bool load_settings_core(
      const std::string &settings_file, bool warn_if_empty,
      FunctionRef<bool(const fs::path &)> load_at) {
    if (settings_file.empty()) {
      if (warn_if_empty) log_warn("Settings file not specified");
      return false;
    }
    const fs::path settings_path = resolve_path(settings_file);
    std::ifstream ifs(settings_path);
    if (!ifs.is_open()) {
      log_warn("Failed to find settings file: {}",
               settings_path.string().c_str());
      return false;
    }
    log_trace("Reading settings file: {}", settings_path.string().c_str());
    return load_at(settings_path);
  }

  static bool save_settings_core(
      const std::string &settings_file,
      FunctionRef<bool(const fs::path &)> save_at) {
    if (settings_file.empty()) {
      log_warn("Settings file not specified");
      return false;
    }
    const fs::path settings_path = resolve_path(settings_file);
    std::error_code ec;
    fs::create_directories(settings_path.parent_path(), ec);
    return save_at(settings_path);
  }

  // Helper functions for loading/saving
#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON) || \
    (!defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY) && \
     !defined(AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING))
  template <typename SettingsData>
  static bool load_from_json(ProvidesSettings<SettingsData> *provider,
                             const fs::path &settings_path) {
    return settings_detail::load_file_core(
        settings_path, type_name<SettingsData>(), "loaded from JSON",
        "Failed to parse settings JSON", [&](std::ifstream &ifs) {
          json j;
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
          const std::string raw = settings_detail::read_all(ifs);
          ifs.close();
          j = settings_preserve::parse_tolerant(raw);
          provider->raw_settings_text = raw;
#else
          ifs >> j;
          ifs.close();
#endif
          provider->data = SettingsData::from_json(j);
        });
  }
#endif

#if defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
  template <typename SettingsData>
  static bool load_from_bitsery(ProvidesSettings<SettingsData> *provider,
                                const fs::path &settings_path) {
    return settings_detail::load_file_core(
        settings_path, type_name<SettingsData>(), "loaded from bitsery",
        "Failed to parse settings bitsery", [&](std::ifstream &ifs) {
          std::string buffer = settings_detail::read_all(ifs);
          ifs.close();
          bitsery::quickDeserialization<BitsInputAdapter>(
              {buffer.begin(), buffer.size()}, provider->data);
        });
  }
#endif

  // Raw string format (default) - always available
  template <typename SettingsData>
  static bool load_from_raw_string(ProvidesSettings<SettingsData> *provider,
                                   const fs::path &settings_path) {
    return settings_detail::load_file_core(
        settings_path, type_name<SettingsData>(), "loaded from raw string",
        "Failed to parse settings from raw string", [&](std::ifstream &ifs) {
          const std::string content = settings_detail::read_all(ifs);
          ifs.close();
          provider->data = SettingsData::from_string(content);
        });
  }

#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON) || \
    (!defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY) && \
     !defined(AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING))
  template <typename SettingsData>
  static bool save_to_json(ProvidesSettings<SettingsData> *provider,
                           const fs::path &settings_path) {
    return settings_detail::save_file_core(
        settings_path, type_name<SettingsData>(), "saved to JSON",
        "Failed to serialize settings to JSON",
        [&] {
          json j = provider->data.to_json();
          std::string content = j.dump(2);
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
          if (!provider->raw_settings_text.empty()) {
            auto spliced =
                settings_preserve::splice(provider->raw_settings_text, j);
            if (!spliced.empty()) content = spliced;
          }
#endif
          return content;
        },
        [&](const std::string &content) {
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
          provider->raw_settings_text = content;
#else
          (void)content;
#endif
        });
  }
#endif

#if defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
  template <typename SettingsData>
  static bool save_to_bitsery(ProvidesSettings<SettingsData> *provider,
                              const fs::path &settings_path) {
    return settings_detail::save_file_core(
        settings_path, type_name<SettingsData>(), "saved to bitsery",
        "Failed to serialize settings with bitsery", [&] {
          BitsBuffer buffer;
          bitsery::quickSerialization<BitsOutputAdapter>(buffer, provider->data);
          return buffer;
        });
  }
#endif

  // Raw string format (default) - always available
  template <typename SettingsData>
  static bool save_to_raw_string(ProvidesSettings<SettingsData> *provider,
                                 const fs::path &settings_path) {
    return settings_detail::save_file_core(
        settings_path, type_name<SettingsData>(), "saved to raw string",
        "Failed to serialize settings to raw string",
        [&] { return provider->data.to_string(); });
  }

  // The format this build selected, named once rather than at the startup
  // system, load(), and save() separately.
  template <typename SettingsData>
  static bool load_provider_at(ProvidesSettings<SettingsData> *provider,
                               const fs::path &settings_path) {
#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON)
    return load_from_json(provider, settings_path);
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
    return load_from_bitsery(provider, settings_path);
#else
    return load_from_raw_string(provider, settings_path);
#endif
  }

  template <typename SettingsData>
  static bool save_provider_at(ProvidesSettings<SettingsData> *provider,
                               const fs::path &settings_path) {
#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON)
    return save_to_json(provider, settings_path);
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
    return save_to_bitsery(provider, settings_path);
#else
    return save_to_raw_string(provider, settings_path);
#endif
  }

  // System to load settings on startup
  template <typename SettingsData>
  struct SettingsLoadSystem : System<ProvidesSettings<SettingsData>> {
    virtual void once(float) override {
      auto *provider =
          EntityHelper::get_singleton_cmp<ProvidesSettings<SettingsData>>();
      if (!provider) return;
      load_settings_core(provider->settings_file, false,
                         [&](const fs::path &settings_path) {
                           return load_provider_at(provider, settings_path);
                         });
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
      settings_detail::not_initialized();
      static SettingsData fallback;
      return fallback;
    }
    return provider->data;
  }

  template <typename SettingsData> static const SettingsData &get_data_const() {
    auto *provider = get_provider<SettingsData>();
    if (!provider) {
      settings_detail::not_initialized();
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
      settings_detail::not_initialized();
      return;
    }
    provider->on_change_callbacks.push_back(callback);
  }

  template <typename SettingsData> static bool load() {
    auto *provider = get_provider<SettingsData>();
    if (!provider) {
      settings_detail::not_initialized();
      return false;
    }
    return load_settings_core(provider->settings_file, true,
                              [&](const fs::path &settings_path) {
                                return load_provider_at(provider, settings_path);
                              });
  }

  template <typename SettingsData> static bool save() {
    auto *provider = get_provider<SettingsData>();
    if (!provider) {
      settings_detail::not_initialized();
      return false;
    }
    return save_settings_core(provider->settings_file,
                              [&](const fs::path &settings_path) {
                                return save_provider_at(provider, settings_path);
                              });
  }

  static fs::path get_save_path() { return root_path(); }
};

// Compile-time verification that settings satisfies the PluginCore concept
static_assert(developer::PluginCore<settings>,
              "settings must implement the core plugin interface");

template <typename GameSettings> struct SettingsPlugin {
  GameSettings data{};
  std::string file{};

  void install(PluginContext &ctx) const {
    ctx.ensure_singleton<settings::ProvidesSettings<GameSettings>>(data, file);
    ctx.add_system(Stage::Update,
                   std::make_unique<settings::SettingsLoadSystem<GameSettings>>());
    ctx.add_system(Stage::Update,
                   std::make_unique<settings::SettingsSaveSystem<GameSettings>>());
  }
};

} // namespace afterhours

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
    // What makes the systems safe to register. load_attempted stops the load
    // system re-reading (and re-warning about) the file every frame, loaded
    // says whether there was one, and dirty is the only reason the save
    // system writes. Dirty is explicit rather than detected, because
    // SettingsData needn't be comparable and serializing it every frame to
    // find out would cost more than the save.
    bool load_attempted = false;
    bool loaded = false;
    bool dirty = false;

    void mark_dirty() { dirty = true; }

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

  // Helper functions for loading/saving
#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON) || \
    (!defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY) && \
     !defined(AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING))
  template <typename SettingsData>
  static bool load_from_json(ProvidesSettings<SettingsData> *provider,
                             const fs::path &settings_path) {
    json j;
    try {
      std::ifstream ifs(settings_path);
      if (!ifs.is_open()) {
        log_warn("Failed to open settings file: {}",
                 settings_path.string().c_str());
        return false;
      }
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
      std::string raw((std::istreambuf_iterator<char>(ifs)),
                      std::istreambuf_iterator<char>());
      ifs.close();
      j = settings_preserve::parse_tolerant(raw);
      provider->raw_settings_text = raw;
#else
      ifs >> j;
      ifs.close();
#endif
      provider->data = SettingsData::from_json(j);
      log_info("{} loaded from JSON: {}", type_name<SettingsData>(),
               settings_path.string().c_str());
      return true;
    } catch (const std::exception &e) {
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

  // Loads once, on the first frame it runs. A missing file warns that once
  // and leaves the defaults in place; settings::load() is there for a game
  // that really does want to read the file again, and it resets the flags
  // honestly either way.
  template <typename SettingsData>
  struct SettingsLoadSystem : System<ProvidesSettings<SettingsData>> {
    virtual void once(float) override {
      auto *provider =
          EntityHelper::get_singleton_cmp<ProvidesSettings<SettingsData>>();
      if (!provider || provider->settings_file.empty() ||
          provider->load_attempted) {
        return;
      }
      settings::load<SettingsData>();
    }
  };

  // Writes when the data is marked dirty, and flushes what's left when the
  // system goes away, which is the shutdown a game gets from dropping its
  // SystemManager. A clean provider isn't touched at all, so registering
  // this doesn't churn the file's mtime or fight an external editor. A
  // failed write leaves dirty set, because the change still isn't on disk.
  template <typename SettingsData>
  struct SettingsSaveSystem : System<ProvidesSettings<SettingsData>> {
    ~SettingsSaveSystem() override { flush(); }

    virtual void once(float) override { flush(); }

    static void flush() {
      auto *provider =
          EntityHelper::get_singleton_cmp<ProvidesSettings<SettingsData>>();
      if (!provider || provider->settings_file.empty() || !provider->dirty) {
        return;
      }
      settings::save<SettingsData>();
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

    provider->load_attempted = true;
    std::ifstream ifs(settings_path);
    if (!ifs.is_open()) {
      log_warn("Failed to find settings file: {}",
               settings_path.string().c_str());
      provider->loaded = false;
      return false;
    }

    log_trace("Reading settings file: {}", settings_path.string().c_str());

#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON)
    provider->loaded = load_from_json(provider, settings_path);
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
    provider->loaded = load_from_bitsery(provider, settings_path);
#else
    // Default: raw_string
    provider->loaded = load_from_raw_string(provider, settings_path);
#endif
    if (provider->loaded) provider->dirty = false;
    return provider->loaded;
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
    const bool saved = save_to_json(provider, settings_path);
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
    const bool saved = save_to_bitsery(provider, settings_path);
#else
    // Default: raw_string
    const bool saved = save_to_raw_string(provider, settings_path);
#endif
    if (saved) provider->dirty = false;
    return saved;
  }

  // Tell the save system there's something to write. Mutating get_data()
  // doesn't do it for you, for the reason on ProvidesSettings::dirty.
  template <typename SettingsData> static void mark_dirty() {
    if (auto *provider = get_provider<SettingsData>()) provider->mark_dirty();
  }

  // The explicit shutdown flush, for a game that tears its entities down
  // before its SystemManager (the save system's destructor covers the other
  // order). True when nothing was dirty, because then the disk is current.
  template <typename SettingsData> static bool shutdown() {
    auto *provider = get_provider<SettingsData>();
    if (!provider || !provider->dirty) return true;
    return save<SettingsData>();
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

#pragma once

#include <exception>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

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
#define AFTERHOURS_SETTINGS_JSON_AVAILABLE 1
#endif

#if defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
#ifndef AFTER_HOURS_USE_BITSERY
#error                                                                         \
    "AFTER_HOURS_USE_BITSERY must be defined when using bitsery output format"
#endif
#ifndef BITSERY_BITSERY_H
#error                                                                         \
    "Bitsery headers must be included before settings_string.h when using bitsery output format"
#endif
using BitsBuffer = std::string;
using BitsOutputAdapter = bitsery::OutputBufferAdapter<BitsBuffer>;
using BitsInputAdapter = bitsery::InputBufferAdapter<BitsBuffer>;
#endif

// No format macro = raw string, matching settings::load()/save().
namespace afterhours::settings_string {

namespace detail {
inline void note_error(std::string *error, const char *what) {
  if (error) *error = what;
}
// Every format fails the same way: the exception's words, nothing partial.
template <typename T, typename F>
T guarded(F &&run, T fallback, std::string *error) {
  try {
    return run();
  } catch (const std::exception &e) {
    note_error(error, e.what());
    return fallback;
  }
}
}

#ifdef AFTERHOURS_SETTINGS_JSON_AVAILABLE
template <typename SettingsData>
std::optional<std::string> serialize_json(const SettingsData &data,
                                          std::string_view previous = {},
                                          std::string *error = nullptr) {
  return detail::guarded([&]() -> std::optional<std::string> {
    json j = data.to_json();
    std::string content = j.dump(2);
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
    if (!previous.empty()) {
      auto spliced =
          settings_preserve::splice(std::string(previous), j);
      if (!spliced.empty()) content = spliced;
    }
#else
    (void)previous;
#endif
    return content;
  }, std::optional<std::string>{}, error);
}

template <typename SettingsData>
// False leaves out untouched; previous text preserves JSON comments.
bool deserialize_json(std::string_view text, SettingsData &out,
                      std::string *error = nullptr) {
  return detail::guarded([&] {
#ifdef AFTERHOURS_SETTINGS_BUILTIN_JSON
    json j = settings_preserve::parse_tolerant(std::string(text));
#else
    json j;
    std::istringstream in{std::string(text)};
    in >> j;
    if (in.fail()) {
      detail::note_error(error, "custom JSON parser rejected the text");
      return false;
    }
#endif
    out = SettingsData::from_json(j);
    return true;
  }, false, error);
}
#endif

template <typename SettingsData>
std::optional<std::string> serialize_raw(const SettingsData &data,
                                         std::string *error = nullptr) {
  return detail::guarded(
      [&]() -> std::optional<std::string> { return data.to_string(); },
      std::optional<std::string>{}, error);
}

template <typename SettingsData>
bool deserialize_raw(std::string_view text, SettingsData &out,
                     std::string *error = nullptr) {
  return detail::guarded([&] {
    out = SettingsData::from_string(std::string(text));
    return true;
  }, false, error);
}

#if defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
template <typename SettingsData>
std::optional<std::string> serialize_bitsery(const SettingsData &data,
                                             std::string *error = nullptr) {
  return detail::guarded([&]() -> std::optional<std::string> {
    BitsBuffer buffer;
    bitsery::quickSerialization<BitsOutputAdapter>(buffer, data);
    return buffer;
  }, std::optional<std::string>{}, error);
}

template <typename SettingsData>
bool deserialize_bitsery(std::string_view text, SettingsData &out,
                         std::string *error = nullptr) {
  return detail::guarded([&] {
    std::string buffer(text);
    SettingsData parsed{};
    bitsery::quickDeserialization<BitsInputAdapter>(
        {buffer.begin(), buffer.size()}, parsed);
    out = parsed;
    return true;
  }, false, error);
}
#endif

template <typename SettingsData>
std::optional<std::string> serialize(const SettingsData &data,
                                     std::string_view previous = {},
                                     std::string *error = nullptr) {
#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON)
  return serialize_json(data, previous, error);
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
  (void)previous;
  return serialize_bitsery(data, error);
#else
  (void)previous;
  return serialize_raw(data, error);
#endif
}

template <typename SettingsData>
bool deserialize(std::string_view text, SettingsData &out,
                 std::string *error = nullptr) {
#if defined(AFTERHOURS_SETTINGS_OUTPUT_JSON)
  return deserialize_json(text, out, error);
#elif defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
  return deserialize_bitsery(text, out, error);
#else
  return deserialize_raw(text, out, error);
#endif
}

}

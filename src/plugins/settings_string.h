#pragma once

// Settings as a string, with no ECS and no file.
//
// plant-the-wasteland keeps one save blob (web localStorage on the web
// build), so a plugin that owns its own JSON file and its own singleton
// can't be used at all: the game has to fold the settings into a blob it
// already owns. This header is the string half of settings.h, split out so
// a callback app can include it alone. settings.h runs its file load and
// save through these same functions, which is the point -- the blob and the
// file can't drift into two formats.
//
// What this drags in: json.h (and yyjson.c, which you compile as C) plus
// settings_json_preserve.h when the built-in JSON format is in play, and
// nothing else. No ecs.h, no entity, no singleton, no files.h. Defining
// AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING or _BITSERY drops the JSON headers
// too.
//
// The format macros mean what they mean in settings.h:
//   AFTERHOURS_SETTINGS_OUTPUT_JSON        to_json() / from_json()
//   AFTERHOURS_SETTINGS_OUTPUT_BITSERY     bitsery quick (de)serialization
//   AFTERHOURS_SETTINGS_OUTPUT_RAW_STRING  to_string() / from_string()
// With none of them defined, serialize()/deserialize() use the raw string,
// exactly as settings::load()/save() do today, while the named JSON
// functions stay available because the JSON headers are already there.
//
// JSON keeps the file path's promises, no more: comments and trailing
// commas parse, and passing the previous text back to serialize_json keeps
// those comments and leaves untouched lines byte-stable. A key the data
// type doesn't know is ignored on the way in and gone on the way out. That
// is what the file save has always done, since splice() drops members the
// new document doesn't carry, and quietly preserving them here would make
// the two paths disagree about what a save means.

#include <exception>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

// JSON library. Define JSON_TYPE before including this header to bring
// your own, as settings.h has always allowed.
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

// Bitsery support: games define AFTER_HOURS_USE_BITSERY and include the
// bitsery headers before this file.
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

namespace afterhours::settings_string {

namespace detail {
inline void note_error(std::string *error, const char *what) {
  if (error) *error = what;
}
} // namespace detail

#ifdef AFTERHOURS_SETTINGS_JSON_AVAILABLE
// `previous` is the text this data came from, when the caller kept it. It
// buys comment and formatting preservation; an empty or unusable previous
// text just means a fresh dump, never a failure.
template <typename SettingsData>
std::optional<std::string> serialize_json(const SettingsData &data,
                                          std::string_view previous = {},
                                          std::string *error = nullptr) {
  try {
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
  } catch (const std::exception &e) {
    detail::note_error(error, e.what());
    return std::nullopt;
  }
}

// False leaves `out` untouched, so a caller holding good settings can try
// a blob off disk or out of localStorage without risking them.
template <typename SettingsData>
bool deserialize_json(std::string_view text, SettingsData &out,
                      std::string *error = nullptr) {
  try {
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
    SettingsData parsed = SettingsData::from_json(j);
    out = parsed;
    return true;
  } catch (const std::exception &e) {
    detail::note_error(error, e.what());
    return false;
  }
}
#endif // AFTERHOURS_SETTINGS_JSON_AVAILABLE

template <typename SettingsData>
std::optional<std::string> serialize_raw(const SettingsData &data,
                                         std::string *error = nullptr) {
  try {
    return data.to_string();
  } catch (const std::exception &e) {
    detail::note_error(error, e.what());
    return std::nullopt;
  }
}

template <typename SettingsData>
bool deserialize_raw(std::string_view text, SettingsData &out,
                     std::string *error = nullptr) {
  try {
    SettingsData parsed = SettingsData::from_string(std::string(text));
    out = parsed;
    return true;
  } catch (const std::exception &e) {
    detail::note_error(error, e.what());
    return false;
  }
}

#if defined(AFTERHOURS_SETTINGS_OUTPUT_BITSERY)
// The string here holds binary bytes, embedded NULs included. It's still
// the right shape for a blob, but it isn't text you can put in JSON
// without encoding it first.
template <typename SettingsData>
std::optional<std::string> serialize_bitsery(const SettingsData &data,
                                             std::string *error = nullptr) {
  try {
    BitsBuffer buffer;
    bitsery::quickSerialization<BitsOutputAdapter>(buffer, data);
    return buffer;
  } catch (const std::exception &e) {
    detail::note_error(error, e.what());
    return std::nullopt;
  }
}

template <typename SettingsData>
bool deserialize_bitsery(std::string_view text, SettingsData &out,
                         std::string *error = nullptr) {
  try {
    std::string buffer(text);
    SettingsData parsed{};
    bitsery::quickDeserialization<BitsInputAdapter>(
        {buffer.begin(), buffer.size()}, parsed);
    out = parsed;
    return true;
  } catch (const std::exception &e) {
    detail::note_error(error, e.what());
    return false;
  }
}
#endif

// The format the macros picked, matching settings::load()/save().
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

} // namespace afterhours::settings_string

#pragma once

// The platform calls behind appearance.h and reduced_motion.h, in one
// place so Windows and Linux are not each implemented twice.
//
// Windows is declared, not included: <windows.h> in a header-only library
// leaks its macros into every consumer TU that wanted a bool. The three
// calls used here are stable user32/advapi32 exports.
//
// Linux has no one API. GNOME's settings are the ones with a stable,
// documented key for each question, read through gsettings; no gsettings,
// no key, or a desktop that is not GNOME answers "do not know" rather than
// a guessed false, and callers only seed from an answer. Nothing is cached:
// re-reading on focus is the point.

#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

#if defined(__APPLE__)
#include <objc/message.h>
#include <objc/runtime.h>
#endif

#if defined(_WIN32)
extern "C" {
__declspec(dllimport) int __stdcall SystemParametersInfoW(unsigned action,
                                                           unsigned param,
                                                           void *out,
                                                           unsigned win_ini);
__declspec(dllimport) long __stdcall RegGetValueW(
    void *key, const wchar_t *sub_key, const wchar_t *value,
    unsigned flags, unsigned *type, void *data, unsigned *size);
}
#endif

namespace afterhours {
namespace os {
namespace detail {

inline std::optional<bool> parse_setting_bool(std::string_view text) {
  while (!text.empty() && (text.back() == '\n' || text.back() == '\r' ||
                           text.back() == ' ' || text.back() == '\''))
    text.remove_suffix(1);
  while (!text.empty() && (text.front() == ' ' || text.front() == '\''))
    text.remove_prefix(1);
  if (text == "true" || text == "1" || text == "yes")
    return true;
  if (text == "false" || text == "0" || text == "no")
    return false;
  return std::nullopt;
}

#if defined(__APPLE__)
inline std::optional<bool> mac_workspace_bool(const char *selector) {
  using IdSend = id (*)(id, SEL);
  using BoolSend = bool (*)(id, SEL);
  const id workspace_class = (id)objc_getClass("NSWorkspace");
  if (!workspace_class)
    return std::nullopt;
  const id workspace = ((IdSend)objc_msgSend)(
      workspace_class, sel_registerName("sharedWorkspace"));
  if (!workspace || !sel_registerName(selector))
    return std::nullopt;
  return ((BoolSend)objc_msgSend)(workspace, sel_registerName(selector));
}
#elif defined(_WIN32)
inline std::optional<unsigned> win_personalize(const wchar_t *value) {
  unsigned data = 0, size = sizeof(data);
  const long rc = RegGetValueW(
      (void *)(uintptr_t)0x80000001, // HKEY_CURRENT_USER
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
      value, 0x10 /*RRF_RT_REG_DWORD*/, nullptr, &data, &size);
  return rc == 0 ? std::optional<unsigned>(data) : std::nullopt;
}
inline std::optional<bool> win_spi_bool(unsigned action) {
  int value = 0;
  return SystemParametersInfoW(action, 0, &value, 0)
             ? std::optional<bool>(value != 0)
             : std::nullopt;
}
#elif defined(__linux__)
inline std::optional<std::string> gsettings_get(const char *schema_key) {
  // schema_key is always one of our literals, never caller text.
  std::string command = "gsettings get ";
  command += schema_key;
  command += " 2>/dev/null";
  FILE *pipe = popen(command.c_str(), "r");
  if (!pipe)
    return std::nullopt;
  std::string out;
  char buffer[256];
  while (std::fgets(buffer, sizeof(buffer), pipe))
    out += buffer;
  return pclose(pipe) == 0 && !out.empty()
             ? std::optional<std::string>(out)
             : std::nullopt;
}
inline std::optional<bool> gsettings_bool(const char *schema_key) {
  const auto text = gsettings_get(schema_key);
  return text ? parse_setting_bool(*text) : std::nullopt;
}
#endif

} // namespace detail
} // namespace os
} // namespace afterhours

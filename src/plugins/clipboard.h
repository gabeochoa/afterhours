#pragma once

#include "../config.h"
#include "../warn_once.h"

#include <string>
#include <string_view>
#include <cstdint>
#include <utility>

namespace afterhours {
namespace clipboard {

// Cut to at most max_bytes without splitting a codepoint: a paste field
// with a byte budget should not be handed half an emoji.
inline std::string truncate_utf8(std::string text, size_t max_bytes) {
  if (text.size() <= max_bytes)
    return text;
  size_t end = max_bytes;
  while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
    --end;
  text.resize(end);
  return text;
}

struct Provider {
  virtual ~Provider() = default;
  virtual void set_text(std::string_view text) = 0;
  virtual std::string get_text() const = 0;
  virtual std::string get_text(size_t max_bytes) const {
    return truncate_utf8(get_text(), max_bytes);
  }
};

class MemoryProvider final : public Provider {
 public:
  void set_text(std::string_view text) override {
    text_ = text;
    ++generation_;
  }
  using Provider::get_text; // the budgeted form; overriding one hides both
  std::string get_text() const override { return text_; }
  std::uint64_t generation() const { return generation_; }
  void reset() { text_.clear(); generation_ = 0; }

 private:
  std::string text_;
  std::uint64_t generation_ = 0;
};

namespace detail {
inline thread_local Provider *provider = nullptr;

#ifdef AFTER_HOURS_USE_RAYLIB

// Set the system clipboard to the specified UTF-8 text
inline void set_text(std::string_view text) {
  // raylib's SetClipboardText expects a null-terminated C string
  std::string str(text);
  raylib::SetClipboardText(str.c_str());
}

// Get the current clipboard contents as a UTF-8 string
// Returns empty string if clipboard is empty or doesn't contain text
inline std::string get_text() {
  const char *text = raylib::GetClipboardText();
  if (text == nullptr) {
    return "";
  }
  return std::string(text);
}

// Check if the clipboard contains text
inline bool has_text() {
  const char *text = raylib::GetClipboardText();
  return text != nullptr && text[0] != '\0';
}

#elif defined(AFTER_HOURS_SOKOL)

// Sokol backend — uses sapp clipboard functions.
// Requires desc.enable_clipboard = true in sapp_desc setup.
inline void set_text(std::string_view text) {
  std::string str(text);
  sapp_set_clipboard_string(str.c_str());
}

inline std::string get_text() {
  const char *text = sapp_get_clipboard_string();
  if (text == nullptr) {
    return "";
  }
  return std::string(text);
}

inline bool has_text() {
  const char *text = sapp_get_clipboard_string();
  return text != nullptr && text[0] != '\0';
}

#else

// Fallback implementations when no backend is available
inline void set_text(std::string_view) {
  warn_once(0, "@notimplemented clipboard::set_text on this backend "
               "(no raylib/sokol); text is dropped");
}

inline std::string get_text() {
  warn_once(0, "@notimplemented clipboard::get_text on this backend "
               "(no raylib/sokol); returning empty");
  return "";
}

inline bool has_text() {
  warn_once(0, "@notimplemented clipboard::has_text on this backend "
               "(no raylib/sokol); returning false");
  return false;
}

#endif

}

class ScopedProvider {
 public:
  explicit ScopedProvider(Provider &provider)
      : previous_(std::exchange(detail::provider, &provider)) {}
  ~ScopedProvider() { detail::provider = previous_; }
  ScopedProvider(const ScopedProvider &) = delete;
  ScopedProvider &operator=(const ScopedProvider &) = delete;

 private:
  Provider *previous_;
};

inline void set_text(std::string_view text) {
  if (detail::provider) {
    detail::provider->set_text(text);
    return;
  }
  detail::set_text(text);
}

inline std::string get_text() {
  return detail::provider ? detail::provider->get_text() : detail::get_text();
}

// At most max_bytes, on a codepoint boundary, through whichever layer is
// actually holding the clipboard. Raylib and sokol hand back a whole C
// string, so the backend copy still happens; what this saves is every
// copy after it, and the invalid UTF-8 a byte cut would make.
inline std::string get_text(size_t max_bytes) {
  return detail::provider ? detail::provider->get_text(max_bytes)
                          : truncate_utf8(detail::get_text(), max_bytes);
}

inline bool has_text() {
  return detail::provider ? !detail::provider->get_text().empty() : detail::has_text();
}

} // namespace clipboard
} // namespace afterhours

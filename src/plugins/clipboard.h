#pragma once

#include "../config.h"
#include "../warn_once.h"

#include <string>
#include <string_view>
#include <cstdint>
#include <utility>

namespace afterhours {
namespace clipboard {

struct Provider {
  virtual ~Provider() = default;
  virtual void set_text(std::string_view text) = 0;
  virtual std::string get_text() const = 0;
};

class MemoryProvider final : public Provider {
 public:
  void set_text(std::string_view text) override {
    text_ = text;
    ++generation_;
  }
  std::string get_text() const override { return text_; }
  std::uint64_t generation() const { return generation_; }
  void reset() { text_.clear(); generation_ = 0; }

 private:
  std::string text_;
  std::uint64_t generation_ = 0;
};

namespace detail {
inline thread_local Provider *provider = nullptr;

// Backend C clipboard APIs take and return null-terminated strings.
template <typename Write>
inline void set_c_text(Write write, std::string_view text) {
  write(std::string(text).c_str());
}

template <typename Read> inline std::string get_c_text(Read read) {
  const char *text = read();
  return text ? text : "";
}

template <typename Read> inline bool has_c_text(Read read) {
  const char *text = read();
  return text != nullptr && text[0] != '\0';
}
} // namespace detail
} // namespace clipboard
} // namespace afterhours

// One clipboard API -- detail::set_text / get_text / has_text -- so no caller
// knows the platform or backend.
#if defined(AFTER_HOURS_USE_RAYLIB) && defined(__EMSCRIPTEN__)
#include "clipboard_emscripten.h"
#elif defined(AFTER_HOURS_USE_RAYLIB)
#include "clipboard_raylib.h"
#elif defined(AFTER_HOURS_SOKOL)
#include "clipboard_sokol.h"
#else
#include "clipboard_none.h"
#endif

namespace afterhours {
namespace clipboard {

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

inline bool has_text() {
  return detail::provider ? !detail::provider->get_text().empty()
                          : detail::has_text();
}

} // namespace clipboard
} // namespace afterhours

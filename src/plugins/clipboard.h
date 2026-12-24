#pragma once

#include "../config.h"
#include "../warn_once.h"

#include <string>
#include <string_view>
#include <cstdint>
#include <utility>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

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

#if defined(AFTER_HOURS_USE_RAYLIB) && defined(__EMSCRIPTEN__)

// Raylib's clipboard doesn't reach the browser. SetClipboardText in a 5.5
// web build never calls navigator.clipboard, so a game that copied a share
// code showed "COPIED!" over an untouched clipboard, and mailboy ended up
// carrying its own JavaScript. This is that code, with the read half stated
// plainly.
//
// Writing is a request, not a result. navigator.clipboard.writeText
// returns a promise, and on itch.io the game sits in a cross-origin iframe
// without the clipboard-write grant, so the promise rejects with
// NotAllowedError rather than throwing where a try/catch could see it. The
// rejection therefore falls back to the old synchronous execCommand('copy').
// It settles as a microtask, still inside the click or keypress that asked,
// so the fallback lands before the player can paste anywhere. set_text
// returns void because nothing synchronous knows the outcome; a caller that
// needs certainty doesn't have it on the web.
//
// Reading isn't symmetric and doesn't pretend to be. navigator.clipboard
// .readText is async and prompts for permission, which is a rude thing to
// do to someone who pressed a paste key, so this never calls it. Instead a
// window 'paste' listener keeps the last pasted text, the same approach
// sokol_app takes, and get_text returns that or the game's own last write.
// The browser fires 'paste' between the keydown and the next frame, so an
// ordinary Ctrl+V is in the cache by the time the game asks. What won't
// work is reading a clipboard nobody pasted: before the first paste,
// get_text only knows what the game itself copied. The listener also goes
// in on the first clipboard call rather than at startup, since a header has
// no startup of its own, so a game whose very first clipboard act is a
// Ctrl+V misses that one paste and gets every one after it.
//
// Sokol isn't touched here. sapp already does all of this itself.

// The JavaScript calls, named and kept small. Cache handling and the
// install-once rule live in C++, so tests/web_sim can supply a fake browser
// and still run the real code, while a Node probe runs these bodies. A real
// Emscripten build never defines AFTERHOURS_WEB_SIM.
#if defined(AFTERHOURS_WEB_SIM)
void web_clipboard_install();
void web_clipboard_write(const char *text);
int web_clipboard_read(char *out, int capacity);
#else
inline void web_clipboard_install() {
  EM_ASM({
    if (globalThis.__afterhoursClipboard)
      return;
    var cache = {text : ''};
    globalThis.__afterhoursClipboard = cache;
    window.addEventListener('paste', function(event) {
      if (event.clipboardData)
        cache.text = event.clipboardData.getData('text') || '';
    });
  });
}

inline void web_clipboard_write(const char *text) {
  EM_ASM(
      {
        var text = UTF8ToString($0);
        // The game's own paste should see what it just copied, whichever
        // way the browser took it.
        if (globalThis.__afterhoursClipboard)
          globalThis.__afterhoursClipboard.text = text;
        var fallbackCopy = function(t) {
          try {
            var ta = document.createElement('textarea');
            ta.value = t;
            ta.readOnly = true;
            ta.style.position = 'fixed';
            ta.style.top = '0';
            ta.style.left = '0';
            ta.style.width = '1px';
            ta.style.height = '1px';
            ta.style.opacity = '0';
            ta.style.pointerEvents = 'none';
            document.body.appendChild(ta);
            var previous = document.activeElement;
            ta.focus();
            ta.select();
            try {
              ta.setSelectionRange(0, ta.value.length);
            } catch (e) {}
            try {
              document.execCommand('copy');
            } catch (e) {}
            document.body.removeChild(ta);
            // Keyboard input belongs to the game, not to a textarea that
            // no longer exists.
            var target = (previous && previous !== ta)
                             ? previous
                             : document.getElementById('canvas');
            if (target && target.focus) {
              try {
                target.focus();
              } catch (e) {}
            }
          } catch (e) {}
        };
        try {
          if (navigator.clipboard && navigator.clipboard.writeText) {
            var written = navigator.clipboard.writeText(text);
            if (written && written.catch)
              written.catch(function() { fallbackCopy(text); });
          } else {
            fallbackCopy(text);
          }
        } catch (e) {
          fallbackCopy(text);
        }
      },
      text);
}

// The cached text's length in UTF-8 bytes, copying at most `capacity` of
// them, so a call with no buffer sizes the string exactly.
inline int web_clipboard_read(char *out, int capacity) {
  return EM_ASM_INT(
      {
        var cache = globalThis.__afterhoursClipboard;
        var bytes = new TextEncoder().encode(cache ? cache.text : '');
        if ($0 && $1 > 0)
          HEAPU8.set(bytes.subarray(0, Math.min(bytes.length, $1)), $0);
        return bytes.length;
      },
      out, capacity);
}
#endif

inline void web_clipboard_ensure_installed() {
  static const bool installed = [] {
    web_clipboard_install();
    return true;
  }();
  (void)installed;
}

inline void set_text(std::string_view text) {
  web_clipboard_ensure_installed();
  web_clipboard_write(std::string(text).c_str());
}

inline std::string get_text() {
  web_clipboard_ensure_installed();
  // A paste can land between sizing and copying, though in practice both
  // happen inside one frame. Retry rather than return half a paste.
  for (int attempt = 0; attempt < 3; attempt++) {
    const int length = web_clipboard_read(nullptr, 0);
    if (length <= 0)
      return "";
    std::string text(static_cast<std::size_t>(length), '\0');
    const int copied = web_clipboard_read(text.data(), length);
    if (copied > length)
      continue;
    text.resize(static_cast<std::size_t>(copied < 0 ? 0 : copied));
    return text;
  }
  return "";
}

inline bool has_text() {
  web_clipboard_ensure_installed();
  return web_clipboard_read(nullptr, 0) > 0;
}

#elif defined(AFTER_HOURS_USE_RAYLIB)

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

inline bool has_text() {
  return detail::provider ? !detail::provider->get_text().empty() : detail::has_text();
}

} // namespace clipboard
} // namespace afterhours

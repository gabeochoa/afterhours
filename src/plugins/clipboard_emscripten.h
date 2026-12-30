#pragma once

// Clipboard for clipboard.h on raylib/Emscripten, whose raylib clipboard
// never reaches the browser. Sokol's own clipboard already does.

#include <emscripten.h>

namespace afterhours::clipboard::detail {

// writeText may reject in iframes; fallback copy is async, outcome unknown.
// Reads see cached pastes/own copies; lazy listener misses a first paste.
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
        if (globalThis.__afterhoursClipboard)
          globalThis.__afterhoursClipboard.text = text;
        var fallbackCopy = function(t) {
          try {
            var ta = document.createElement('textarea');
            ta.value = t;
            ta.readOnly = true;
            ta.style.cssText =
                'position:fixed;top:0;left:0;width:1px;height:1px;' +
                'opacity:0;pointer-events:none';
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

// Returns UTF-8 byte length; null out sizes it.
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
  set_c_text(web_clipboard_write, text);
}

inline std::string get_text() {
  web_clipboard_ensure_installed();
  // Retry if a paste lands between sizing and copying.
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

} // namespace afterhours::clipboard::detail

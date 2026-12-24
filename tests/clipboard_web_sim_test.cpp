// The raylib clipboard on the web, compiled as __EMSCRIPTEN__ against
// tests/web_sim.
//
// Raylib itself is stubbed with counters, which is the point: the bug was
// that SetClipboardText never reaches the browser, so the web arm shouldn't
// call it at all. The three JavaScript bridges are faked; install-once,
// sizing, retries, and the provider seam are the shipped C++. The real
// JavaScript runs under Node at the end, including the itch.io case where
// writeText rejects and the execCommand fallback has to give focus back.
//
// Nothing here went through emcc, and no browser granted or refused a real
// clipboard permission.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace raylib {
inline int set_calls = 0;
inline int get_calls = 0;
inline void SetClipboardText(const char *) { set_calls++; }
inline const char *GetClipboardText() {
  get_calls++;
  return "raylib's own buffer";
}
} // namespace raylib

#define AFTER_HOURS_USE_RAYLIB 1
#include <afterhours/src/plugins/clipboard.h>

#ifndef AFTERHOURS_TEST_ROOT
#error "AFTERHOURS_TEST_ROOT must name the checkout (tests/Makefile sets it)"
#endif
#ifndef __EMSCRIPTEN__
#error "this test only means something compiled as the web build"
#endif

namespace {

std::string cache;
int installs = 0;
int writes = 0;
bool grow_once = false;

int checks_run = 0;
int checks_passed = 0;
void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

} // namespace

namespace afterhours::clipboard::detail {
void web_clipboard_install() { installs++; }
void web_clipboard_write(const char *text) {
  writes++;
  cache = text;
}
int web_clipboard_read(char *out, int capacity) {
  if (grow_once && out) {
    grow_once = false;
    cache += " and then a paste landed";
  }
  if (out && capacity > 0)
    std::copy_n(cache.begin(),
                std::min<std::size_t>(cache.size(),
                                      static_cast<std::size_t>(capacity)),
                out);
  return static_cast<int>(cache.size());
}
} // namespace afterhours::clipboard::detail

int main() {
  using namespace afterhours;

  check(!clipboard::has_text(), "nothing is cached before a copy or a paste");
  check(installs == 1, "the first clipboard call installs the paste listener");

  clipboard::set_text("MB1-share-📬");
  check(writes == 1 && cache == "MB1-share-📬",
        "a copy goes to the browser bridge, UTF-8 intact");
  check(raylib::set_calls == 0,
        "and never to raylib, whose web clipboard reaches nobody");
  check(clipboard::get_text() == "MB1-share-📬",
        "the game can paste back what it copied");
  check(clipboard::has_text(), "has_text sees it");
  check(raylib::get_calls == 0, "the read doesn't ask raylib either");
  check(installs == 1, "later calls don't install another listener");

  // What the paste listener does when the player presses Ctrl+V.
  cache = "pasted from elsewhere\nsecond line";
  check(clipboard::get_text() == "pasted from elsewhere\nsecond line",
        "a paste is what get_text returns, line breaks and all");

  cache = "short";
  grow_once = true;
  check(clipboard::get_text() == "short and then a paste landed",
        "a paste landing between sizing and copying isn't truncated");

  clipboard::set_text(std::string_view("embedded", 4));
  check(cache == "embe", "a string_view copies its length, not its buffer");
  clipboard::set_text("");
  check(!clipboard::has_text() && clipboard::get_text().empty(),
        "copying nothing clears the cache");

  // Test providers still outrank the browser, which the e2e harness relies
  // on to keep its hands off a real clipboard.
  {
    clipboard::MemoryProvider memory;
    clipboard::ScopedProvider scope(memory);
    const int writes_before = writes;
    clipboard::set_text("in memory only");
    check(writes == writes_before && clipboard::get_text() == "in memory only",
          "a scoped provider still intercepts both directions");
  }
  check(clipboard::get_text().empty(), "and the browser cache is back afterward");

  if (std::system("command -v node >/dev/null 2>&1") != 0) {
    std::printf("SKIP: node isn't on PATH, so the EM_ASM bodies didn't run\n");
  } else {
    const std::string root = AFTERHOURS_TEST_ROOT;
    const std::string cmd = "node '" + root +
                            "/tests/web_sim/clipboard_js_probe.mjs' '" + root +
                            "'";
    check(std::system(cmd.c_str()) == 0,
          "the real EM_ASM bodies pass under Node (counts above)");
  }

  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

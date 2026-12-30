// The sokol arm against sapp stubs; raylib, web, and none have their own.

#include <cstdio>
#include <string>

namespace {
std::string cache;
bool absent = false;
int checks = 0;
int failures = 0;
void check(bool ok, const char *what) {
  checks++;
  if (!ok) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}
} // namespace

void sapp_set_clipboard_string(const char *text) { cache = text; }
const char *sapp_get_clipboard_string() {
  return absent ? nullptr : cache.c_str();
}

#define AFTER_HOURS_USE_SOKOL 1
#define SOKOL_GLES3 1
#include <afterhours/src/plugins/clipboard.h>

int main() {
  using namespace afterhours;

  check(!clipboard::has_text(), "an empty sapp clipboard has no text");
  clipboard::set_text(std::string_view("embedded", 4));
  check(cache == "embe", "a string_view copies its length, not its buffer");
  check(clipboard::get_text() == "embe" && clipboard::has_text(),
        "get and has read through sapp");
  absent = true;
  check(clipboard::get_text().empty() && !clipboard::has_text(),
        "a null sapp clipboard is empty, not a crash");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}

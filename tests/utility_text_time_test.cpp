#include <afterhours/src/local_time.h>
#include <afterhours/src/plugins/hex_view.h>
#include <afterhours/src/plugins/ui/text_units.h>
#include <cstdio>
static int checks_run = 0, checks_passed = 0;
static void check_(bool c, const char *e, int l) {
  checks_run++;
  if (c) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check_(static_cast<bool>(e), #e, __LINE__)

using namespace afterhours;
static long long epoch(std::string_view s) {
  auto t = parse_iso8601(s); return t ? std::chrono::duration_cast<std::chrono::seconds>(t->time_since_epoch()).count() : -999;
}
int main() {
  auto chars = [](const std::string &s){ return static_cast<float>(s.size()); };
  // Middle ellipsis keeps head + extension (ellipsis is 3 bytes, so width counts it)
  CHECK(ui::ellipsize_middle("short.txt", 20, chars) == "short.txt");
  CHECK(ui::ellipsize_middle("abcdefghij.txt", 11, chars) == "abcd….txt");
  CHECK(ui::ellipsize_middle("abcdefghij.txt", 2, chars) == "…");
  CHECK(ui::ellipsize_middle("", 2, chars).empty());
  // Grapheme safety: e+combining acute is one unit, never split
  std::string accented = "e\xcc\x81xxxxxxxxxx.png";
  auto out = ui::ellipsize_middle(accented, 13, chars);
  CHECK(out.rfind("e\xcc\x81", 0) == 0);
  CHECK(out.ends_with(".png"));
  // Width function, not length: wide glyphs cost more
  auto wide = [](const std::string &s){ float w=0; for(char c:s) w += c=='W'?3.f:1.f; return w; };
  CHECK(ui::ellipsize_middle("WWWWaaaa", 8, wide, ".") != "WWWWaaaa");
  CHECK(wide(ui::ellipsize_middle("WWWWaaaa", 8, wide, ".")) <= 8);

  CHECK(epoch("1970-01-01T00:00:00Z") == 0);
  CHECK(epoch("2025-11-01T11:04:56Z") == 1761995096);
  CHECK(epoch("2025-11-01T11:04:56") == 1761995096); // no zone = UTC
  CHECK(epoch("2025-11-01 11:04:56Z") == 1761995096);
  CHECK(epoch("2025-11-01T16:34:56+05:30") == 1761995096);
  CHECK(epoch("2025-11-01T16:34:56+0530") == 1761995096);
  CHECK(epoch("2025-11-01T06:04:56-05") == 1761995096);
  CHECK(epoch("2024-02-29T00:00:00Z") > 0);
  CHECK(std::chrono::duration_cast<std::chrono::milliseconds>(parse_iso8601("2025-11-01T11:04:56.2509Z")->time_since_epoch()).count() % 1000 == 250);
  for (auto bad : {"", "2025-11-01", "2025-02-30T00:00:00Z", "2023-02-29T00:00:00Z",
                   "2025-13-01T00:00:00Z", "2025-11-01T24:00:00Z", "2025-11-01T11:04:56junk",
                   "2025/11/01T11:04:56Z", "abcd-11-01T11:04:56Z", "2025-11-01T11:04:56+99:00",
                   "2025-11-01T11:04:56.Z", "2025-11-01T11:04:56+05:99"})
    CHECK(!parse_iso8601(bad).has_value());

  const auto now = std::chrono::system_clock::from_time_t(1761995096);
  auto ago = [&](long long s){ return relative_time(now - std::chrono::seconds(s), now); };
  CHECK(ago(-500) == "now"); CHECK(ago(59) == "now"); CHECK(ago(60) == "1m");
  CHECK(ago(3599) == "59m"); CHECK(ago(3600) == "1h"); CHECK(ago(86399) == "23h");
  CHECK(ago(86400) == "1d"); CHECK(ago(6*86400) == "6d"); CHECK(ago(7*86400) == "1w");
  CHECK(ago(29*86400) == "4w"); CHECK(ago(30*86400) == "1mo"); CHECK(ago(364*86400) == "12mo");
  CHECK(ago(365*86400LL) == "1y"); CHECK(ago(800*86400LL) == "2y");
  CHECK(relative_time({}, now).empty());

  auto hex = hex_view::make(std::string("abc\0\xff\x7f~", 7), 0, 16, 0x10000);
  CHECK(hex.lines.size() == 1);
  CHECK(hex.lines[0].starts_with("00010000  61 62 63 00 ff 7f 7e"));
  CHECK(hex.lines[0].ends_with("|abc...~|"));
  CHECK(!hex.truncated && hex.shown == 7);
  std::string big(5000, 'x');
  auto bounded = hex_view::make(big);
  CHECK(bounded.shown == 4096 && bounded.truncated && bounded.lines.size() == 256);
  CHECK(hex_view::summary(bounded).find("4096 of 5000 loaded bytes (truncated)") != std::string::npos);
  CHECK(hex_view::make("abc", 10).lines.empty());
  CHECK(hex_view::make("abc", 1, static_cast<size_t>(-1)).shown == 2);
  CHECK((hex_view::visible_rows(256, 0.f, 600.f, 20.f) == std::pair<size_t,size_t>{0,32}));
  CHECK((hex_view::visible_rows(256, 5000.f, 600.f, 20.f) == std::pair<size_t,size_t>{248,256}));
  CHECK((hex_view::visible_rows(0, 100.f, 600.f, 20.f) == std::pair<size_t,size_t>{0,0}));
  CHECK((hex_view::visible_rows(10, 0.f, 600.f, 0.f) == std::pair<size_t,size_t>{0,0}));
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run && checks_run > 0 ? 0 : 1;
}

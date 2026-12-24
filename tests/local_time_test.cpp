#include <afterhours/src/local_time.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(expr) check((expr), #expr, __LINE__)

int main() {
  setenv("TZ", "UTC", 1);
  tzset();

  const auto when = std::chrono::system_clock::from_time_t(1761995096);
  const auto t = to_local_time(when);
  CHECK(t.has_value());
  if (t) {
    printf("  %s %s %d %d  %02d:%02d:%02d\n", std::string(t->weekday_name()).c_str(),
           std::string(t->month_name()).c_str(), t->day, t->year, t->hour,
           t->minute, t->second);
    CHECK(t->year == 2025);
    CHECK(t->month == 11);
    CHECK(t->day == 1);
    CHECK(t->weekday == 6);
    CHECK(t->hour == 11);
    CHECK(t->minute == 4);
    CHECK(t->second == 56);
    CHECK(t->weekday_name() == "Sat");
    CHECK(t->month_name() == "Nov");
  }

  setenv("TZ", "America/New_York", 1);
  tzset();
  const auto ny = to_local_time(when);
  CHECK(ny.has_value() && ny->hour == 7);

  CHECK(local_time_now().has_value());

  // ISO 8601: offsets all name one instant, and the same instant written
  // four ways has to come back equal.
  const auto zulu = parse_iso8601("2026-12-24T13:45:09Z");
  CHECK(zulu.has_value());
  CHECK(parse_iso8601("2026-12-24T15:45:09+02:00") == zulu);
  CHECK(parse_iso8601("2026-12-24T15:45:09+0200") == zulu);
  CHECK(parse_iso8601("2026-12-24T15:45:09+02") == zulu);
  CHECK(parse_iso8601("2026-12-24T08:45:09-05:00") == zulu);
  CHECK(parse_iso8601("2026-12-24 13:45:09") == zulu); // no offset means UTC
  CHECK(parse_iso8601("2026-12-24T13:45") ==
        parse_iso8601("2026-12-24T13:45:00Z"));
  CHECK(parse_iso8601("2026-12-24") == parse_iso8601("2026-12-24T00:00:00Z"));
  CHECK(parse_iso8601("2024-02-29").has_value());  // a real leap day
  CHECK(!parse_iso8601("2026-02-29").has_value());
  CHECK(!parse_iso8601("2026-02-30").has_value());
  CHECK(!parse_iso8601("2026-13-01").has_value());
  CHECK(!parse_iso8601("2026-12-24T25:00:00Z").has_value());
  CHECK(!parse_iso8601("2026-12-24T13:45:09+15:00").has_value());
  CHECK(!parse_iso8601("yesterday").has_value());
  CHECK(!parse_iso8601("2026-12-24T13:45:09Z trailing").has_value());
  CHECK(!parse_iso8601("").has_value());

  if (zulu) {
    CHECK(format_iso8601_utc(*zulu) == "2026-12-24T13:45:09Z");
    CHECK(parse_iso8601(format_iso8601_utc(*zulu)) == zulu);
    const auto with_ms = parse_iso8601("2026-12-24T13:45:09.250Z");
    CHECK(with_ms.has_value());
    if (with_ms) {
      CHECK(format_iso8601_utc(*with_ms) == "2026-12-24T13:45:09.250Z");
      CHECK(*with_ms - *zulu == std::chrono::milliseconds{250});
    }
    // Extra fraction digits truncate rather than failing the whole parse.
    CHECK(parse_iso8601("2026-12-24T13:45:09.2509Z") == with_ms);
    // An instant before the epoch still formats and round-trips.
    const auto old = parse_iso8601("1969-07-20T20:17:00Z");
    CHECK(old.has_value() && format_iso8601_utc(*old) == "1969-07-20T20:17:00Z");

    using namespace std::chrono;
    CHECK(relative_time(*zulu, *zulu) == "just now");
    CHECK(relative_time(*zulu, *zulu + seconds{59}) == "just now");
    CHECK(relative_time(*zulu, *zulu + minutes{1}) == "1 minute ago");
    CHECK(relative_time(*zulu, *zulu + minutes{59}) == "59 minutes ago");
    CHECK(relative_time(*zulu, *zulu + hours{1}) == "1 hour ago");
    CHECK(relative_time(*zulu, *zulu + hours{23}) == "23 hours ago");
    CHECK(relative_time(*zulu, *zulu + days{1}) == "1 day ago");
    CHECK(relative_time(*zulu, *zulu + days{6}) == "6 days ago");
    CHECK(relative_time(*zulu, *zulu + days{14}) == "2 weeks ago");
    CHECK(relative_time(*zulu, *zulu + days{90}) == "3 months ago");
    CHECK(relative_time(*zulu, *zulu + days{800}) == "2 years ago");
    CHECK(relative_time(*zulu + hours{3}, *zulu) == "in 3 hours");
    CHECK(relative_time(*zulu + days{1}, *zulu) == "in 1 day");
  }


  printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}


#include <afterhours/src/byte_cache.h>
#include <afterhours/src/core/text_cache.h>

#include <cstdio>
#include <memory>
#include <string>
#include <utility>

using namespace afterhours;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

static int counted_copies = 0;
static std::size_t str_cost(const std::string &v) { return v.size(); }

int main() {
  {
    ByteCache<std::string, std::string> c(10, &str_cost);
    CHECK(c.put("a", std::string("12345")));
    CHECK(c.put("b", std::string("1234")));
    CHECK(c.accounted_bytes() == 9);
    CHECK(c.size() == 2);
    const std::string *v = c.get("a");
    CHECK(v != nullptr && *v == "12345");
    CHECK(c.get("nope") == nullptr);
    auto s = c.stats();
    CHECK(s.hits == 1 && s.misses == 1 && s.evictions == 0);
    CHECK(s.accounted_bytes == 9 && s.entries == 2 && s.budget_bytes == 10);
  }

  {
    ByteCache<std::string, std::string> c(10, &str_cost);
    c.put("a", std::string("12345"));
    c.put("b", std::string("1234"));
    CHECK(c.get("a") != nullptr);
    CHECK(c.put("c", std::string("12")));
    CHECK(c.contains("a") && c.contains("c") && !c.contains("b"));
    CHECK(c.accounted_bytes() == 7);
    CHECK(c.stats().evictions == 1);
  }

  {
    ByteCache<std::string, std::string> c(4, &str_cost);
    CHECK(c.put("a", std::string("12")));
    CHECK(!c.put("big", std::string("12345")));
    CHECK(!c.contains("big") && c.contains("a"));
    CHECK(c.accounted_bytes() == 2);
    CHECK(c.stats().rejections == 1);
    CHECK(!c.put("a", std::string("12345")));
    const std::string *v = c.get("a");
    CHECK(v != nullptr && *v == "12");
  }

  {
    ByteCache<int, std::string> c(
        10, [](const std::string &v) { return v.size(); });
    c.put(1, std::string("12345"));
    c.put(2, std::string("12345"));
    CHECK(c.put(1, std::string("1")));
    CHECK(c.accounted_bytes() == 6);
    CHECK(c.put(3, std::string("12345")));
    CHECK(c.contains(1) && c.contains(3) && !c.contains(2));
    CHECK(c.stats().evictions == 1);
  }

  {
    ByteCache<int, std::string> c(
        100, [](const std::string &v) { return v.size(); });
    c.put(1, std::string(30, 'a'));
    c.put(2, std::string(30, 'b'));
    c.put(3, std::string(30, 'c'));
    CHECK(c.get(1) != nullptr);
    c.shrink_to(60);
    CHECK(c.accounted_bytes() == 60 && c.budget() == 100);
    CHECK(!c.contains(2) && c.contains(1) && c.contains(3));
    CHECK(c.stats().evictions == 1);
    c.set_budget(30);
    CHECK(c.accounted_bytes() == 30 && c.size() == 1 && c.contains(1));
    CHECK(c.erase(1));
    CHECK(!c.erase(1));
    CHECK(c.accounted_bytes() == 0);
    c.put(9, std::string("xy"));
    c.clear();
    CHECK(c.empty() && c.accounted_bytes() == 0);
    CHECK(c.stats().hits == 1);
    c.reset_stats();
    CHECK(c.stats().hits == 0 && c.stats().misses == 0);
  }

  {
    ByteCache<int, int> c(0, [](const int &) { return std::size_t{0}; });
    CHECK(c.put(1, 42));
    CHECK(c.accounted_bytes() == 0 && c.size() == 1);
    ByteCache<int, std::string> priced(
        0, [](const std::string &v) { return v.size() + 1; });
    CHECK(!priced.put(1, std::string("")));
    CHECK(priced.stats().rejections == 1);
  }

  {
    ByteCache<int, double> c(sizeof(double) * 2);
    CHECK(c.put(1, 1.5));
    CHECK(c.put(2, 2.5));
    CHECK(c.put(3, 3.5));
    CHECK(!c.contains(1) && c.size() == 2);
    CHECK(c.accounted_bytes() == sizeof(double) * 2);
  }

  {
    ui::TextMeasureCache cache([](std::string_view text, std::string_view,
                                   float font_size, float) {
      return Vector2Type{static_cast<float>(text.size()) * font_size, font_size};
    });
    (void)cache.measure("hello", "face", 10.f);
    (void)cache.measure("hello", "face", 10.f);
    CHECK(cache.hits() == 1 && cache.misses() == 1);
    CHECK(cache.size() == 1);
    CHECK(cache.accounted_bytes() > 0);
    CHECK(cache.byte_stats().accounted_bytes == cache.accounted_bytes());
    cache.set_max_entries(2);
    (void)cache.measure("aa", "face", 10.f);
    (void)cache.measure("bbb", "face", 10.f);
    (void)cache.measure("cccc", "face", 10.f);
    CHECK(cache.size() <= 2);
    cache.clear();
    CHECK(cache.size() == 0 && cache.accounted_bytes() == 0);
  }

  {
    ByteCache<std::string, std::string> c(
        64, [](const std::string &key, const std::string &value) {
          return key.capacity() + value.size() + 16;
        });
    const std::string key = "a-key-long-enough-to-allocate";
    CHECK(c.put(key, std::string("12345")));
    CHECK(c.accounted_bytes() == key.capacity() + 5 + 16);
    CHECK(c.stats().resident_bytes == c.accounted_bytes());
    CHECK(c.stats().retained_bytes == 0);
  }

  {
    ByteCache<std::string, std::string> c(10, &str_cost);
    auto held = c.put_shared("a", std::string("12345"));
    CHECK(held && *held == "12345");
    CHECK(c.put("b", std::string("12345")));
    CHECK(c.get("b") != nullptr);
    CHECK(!c.put("c", std::string("123456")));
    CHECK(c.contains("a") && c.contains("b") && !c.contains("c"));
    CHECK(*held == "12345");
    CHECK(c.resident_bytes() == 10 && c.retained_bytes() == 0);
    c.erase("a");
    CHECK(c.resident_bytes() == 5 && c.retained_bytes() == 5);
    CHECK(c.accounted_bytes() == 10);
    held.reset();
    CHECK(c.retained_bytes() == 0);
    CHECK(c.put("c", std::string("12345")));
  }

  {
    ByteCache<int, std::string> c(10, &str_cost);
    c.put(1, std::string("12345"));
    auto held = c.get_shared(1);
    c.clear();
    CHECK(c.empty() && c.resident_bytes() == 0 && c.retained_bytes() == 5);
    CHECK(held && *held == "12345");
    CHECK(!c.put(2, std::string("123456")));
    held.reset();
    CHECK(c.accounted_bytes() == 0 && c.put(2, std::string("123456")));
  }

  {
    struct Counted {
      int id = 0;
            Counted() = default;
      explicit Counted(int i) : id(i) {}
      Counted(const Counted &other) : id(other.id) { ++counted_copies; }
      Counted(Counted &&) = default;
      Counted &operator=(const Counted &other) {
        id = other.id;
        ++counted_copies;
        return *this;
      }
      Counted &operator=(Counted &&) = default;
      bool operator==(const Counted &) const = default;
    };
    struct CountedHash {
      std::size_t operator()(const Counted &key) const {
        return static_cast<std::size_t>(key.id);
      }
    };
    ByteCache<Counted, std::string,
              std::function<std::size_t(const Counted &, const std::string &)>,
              CountedHash>
        c(100, [](const Counted &, const std::string &v) { return v.size(); });
    Counted key(7);
    counted_copies = 0;
    CHECK(c.put(std::move(key), std::string("value")));
    CHECK(counted_copies == 0);
    CHECK(c.get(Counted(7)) != nullptr);
    CHECK(counted_copies == 0);
  }

  {
    ByteCache<int, std::string> c(100, &str_cost);
    c.put(1, std::string("12345"));
    auto held = c.get_shared(1);
    c.set_cost([](const int &, const std::string &v) { return v.size() * 2; });
    CHECK(c.accounted_bytes() == 10 && c.retained_bytes() == 0);
    c.erase(1);
    CHECK(c.retained_bytes() == 10);
    held.reset();
  }

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

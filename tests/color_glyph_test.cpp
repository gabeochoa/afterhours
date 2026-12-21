// color_glyph_test.cpp
// The backend-agnostic half of colour emoji: which clusters are colour
// clusters, the provider seam, and the CPU atlas. A fake provider stands
// in for the system, so this runs anywhere; the real face and the pixels
// are sokol_color_emoji_test.

#include <afterhours/src/color_glyph.h>

#include <cstdio>
#include <string>
#include <vector>

namespace cg = afterhours::color_glyph;

static int failures = 0;
static int checks = 0;
#define CHECK(condition)                                                       \
  do {                                                                         \
    checks++;                                                                  \
    if (!(condition)) {                                                        \
      std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition);       \
      failures++;                                                              \
    }                                                                          \
  } while (0)

static std::string shape(const std::string &text) {
  std::string out;
  for (const cg::Segment &s : cg::segment(text)) {
    out += s.colour ? 'C' : 'T';
    out += std::to_string(s.end - s.begin);
    out += ' ';
  }
  return out;
}

static void clusters() {
  CHECK(shape("plain ascii") == "T11 ");
  CHECK(shape("caf\xC3\xA9") == "T5 ");
  CHECK(shape("hi \xF0\x9F\x98\x80 there") == "T3 C4 T6 "); // 😀
  // Text defaults stay text, with or without the selector that says so.
  CHECK(shape("a\xE2\x98\x83" "b") == "T5 ");               // ☃
  CHECK(shape("\xE2\x98\x83\xEF\xB8\x8E") == "T6 ");        // ☃︎
  CHECK(shape("\xF0\x9F\x98\x80\xEF\xB8\x8E") == "T7 ");    // 😀︎ asked text
  CHECK(shape("\xE2\x98\x83\xEF\xB8\x8F") == "C6 ");        // ☃️
  CHECK(shape("\xE2\x9D\xA4\xEF\xB8\x8F") == "C6 ");        // ❤️
  CHECK(shape("\xE2\xAD\x90") == "C3 ");                    // ⭐ default emoji
  CHECK(shape("\xE2\x98\x85") == "T3 ");                    // ★ is a dingbat
  // One glyph each, however many codepoints they took to say.
  CHECK(shape("\xF0\x9F\x91\xA8\xF0\x9F\x8F\xBD\xE2\x80\x8D\xF0\x9F\x92\xBB") ==
        "C15 "); // 👨🏽‍💻
  CHECK(shape("\xE2\x9D\xA4\xEF\xB8\x8F\xE2\x80\x8D\xF0\x9F\x94\xA5") ==
        "C13 "); // ❤️‍🔥
  CHECK(shape("\xF0\x9F\x8F\xB3\xEF\xB8\x8F\xE2\x80\x8D\xF0\x9F\x8C\x88") ==
        "C14 "); // 🏳️‍🌈
  CHECK(shape("\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD") == "C8 "); // 👍🏽
  CHECK(shape("3\xEF\xB8\x8F\xE2\x83\xA3!") == "C7 T1 ");    // 3️⃣
  CHECK(shape("#\xE2\x83\xA3") == "C4 ");                     // #⃣, no selector
  CHECK(shape("\xF0\x9F\x87\xBA\xF0\x9F\x87\xB8\xF0\x9F\x87\xAB\xF0\x9F\x87\xB7") ==
        "C8 C8 "); // 🇺🇸🇫🇷 pairs, not one four-letter flag
  CHECK(shape("\xF0\x9F\x87\xBA") == "T4 "); // half a flag draws nothing
  // 🏴󠁧󠁢󠁥󠁮󠁧󠁿 England, in tags.
  CHECK(shape("\xF0\x9F\x8F\xB4\xF3\xA0\x81\xA7\xF3\xA0\x81\xA2\xF3\xA0\x81\xA5"
              "\xF3\xA0\x81\xAE\xF3\xA0\x81\xA7\xF3\xA0\x81\xBF") == "C28 ");
  // A ZWJ that joins nothing colour does not swallow the next word.
  CHECK(shape("\xF0\x9F\x98\x80\xE2\x80\x8D" "abc") == "C4 T6 ");
  // A skin tone on its own is not a person.
  CHECK(shape("\xF0\x9F\x8F\xBD") == "T4 ");
  // Digits are digits until a keycap says otherwise.
  CHECK(shape("2026-12-21") == "T10 ");
  CHECK(!cg::may_contain("the quick brown fox"));
  CHECK(cg::may_contain("caf\xC3\xA9"));
  // Truncated and invalid bytes stay text and stay in bounds.
  CHECK(shape("a\xF0\x9F\x98") == "T4 ");
  CHECK(shape("a\xFF\xFE" "b") == "T4 ");
  CHECK(shape("") == "");
}

static void atlas() {
  int asked = 0;
  cg::set_provider([&](std::string_view cluster,
                       float em) -> std::optional<cg::Raster> {
    asked++;
    if (cluster == "refuse")
      return std::nullopt;
    cg::Raster r;
    r.width = static_cast<int>(em) + 2;
    r.height = static_cast<int>(em) + 2;
    r.advance = em;
    r.left = -1.f;
    r.top = -em * 0.875f;
    r.rgba.assign(static_cast<std::size_t>(r.width) * r.height * 4, 200);
    return r;
  });
  CHECK(cg::has_provider());

  const cg::Glyph *a = cg::glyph_for("a-cluster", 32.4f);
  CHECK(a != nullptr);
  CHECK(a && a->raster_em == 32.f); // whole device pixels
  CHECK(a && a->advance == 32.f);
  CHECK(a && a->slot.page == 0);
  const int after_first = asked;
  CHECK(cg::glyph_for("a-cluster", 31.6f) == a); // same quantised size
  CHECK(asked == after_first);
  CHECK(cg::glyph_for("a-cluster", 16.f) != a); // a size is its own raster

  // A refusal is remembered: a message on screen asks once, not a frame.
  CHECK(cg::glyph_for("refuse", 32.f) == nullptr);
  const int after_refusal = asked;
  CHECK(cg::glyph_for("refuse", 32.f) == nullptr);
  CHECK(asked == after_refusal);

  // Shelves do not overlap, and a full page is a new page rather than a
  // moved one -- quads queued this frame hold UVs into the old page.
  std::vector<cg::Slot> slots;
  for (int i = 0; i < 40; i++) {
    const cg::Glyph *g =
        cg::glyph_for("big-" + std::to_string(i), 200.f);
    CHECK(g != nullptr);
    if (g)
      slots.push_back(g->slot);
  }
  CHECK(cg::pages().size() > 1);
  bool overlap = false;
  for (std::size_t i = 0; i < slots.size(); i++)
    for (std::size_t j = i + 1; j < slots.size(); j++) {
      const cg::Slot &x = slots[i];
      const cg::Slot &y = slots[j];
      if (x.page == y.page && x.x < y.x + y.width && y.x < x.x + x.width &&
          x.y < y.y + y.height && y.y < x.y + x.height)
        overlap = true;
    }
  CHECK(!overlap);
  for (const cg::Slot &s : slots)
    CHECK(s.x + s.width <= cg::kPageSize && s.y + s.height <= cg::kPageSize);
  // The first glyph is where it was.
  CHECK(cg::glyph_for("a-cluster", 32.f)->slot.page == 0);

  // A raster that lies about its pixels is refused, not copied.
  cg::set_provider([](std::string_view, float) -> std::optional<cg::Raster> {
    cg::Raster r;
    r.width = 10;
    r.height = 10;
    r.advance = 10.f;
    r.rgba.assign(12, 0);
    return r;
  });
  CHECK(cg::glyph_for("liar", 32.f) == nullptr);
  CHECK(cg::pages().empty()); // the old provider's art went with it

  const std::uint64_t generation = cg::generation();
  cg::set_provider({});
  CHECK(!cg::has_provider());
  CHECK(cg::generation() != generation);
  CHECK(cg::glyph_for("a-cluster", 32.f) == nullptr);
}

int main() {
  clusters();
  atlas();
  std::printf("color_glyph_test: %d/%d\n", checks - failures, checks);
  return failures ? 1 : 0;
}

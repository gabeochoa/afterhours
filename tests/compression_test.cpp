#include <afterhours/src/compression.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool c, const char *e, int line) {
  run++;
  if (c)
    passed++;
  else
    std::fprintf(stderr, "  FAIL: %s (line %d)\n", e, line);
}
#define CHECK(e) check((e), #e, __LINE__)

using Bytes = std::vector<std::uint8_t>;

static Bytes to_bytes(const std::string &s) { return {s.begin(), s.end()}; }

static Bytes random_bytes(size_t n, std::uint32_t seed = 999) {
  Bytes out(n);
  for (auto &b : out) {
    seed = seed * 1664525u + 1013904223u;
    b = static_cast<std::uint8_t>(seed >> 24);
  }
  return out;
}

static std::string text_like(size_t at_least) {
  const char *words[] = {"entity", "position", "wall",     "customer",
                         "drink",  "queue",    "patience", "transform",
                         "speed",  "item",     "holder",   "furniture",
                         "trigger", "spawner", "recipe",   "progression"};
  std::string out;
  std::uint32_t r = 12345;
  while (out.size() < at_least) {
    r = r * 1664525u + 1013904223u;
    out += words[(r >> 16) % 16];
    out += ' ';
    if (((r >> 24) & 7) == 0)
      out += std::to_string((r >> 8) % 1000) + " ";
  }
  return out;
}

static bool round_trips(const Bytes &data) {
  auto back = decompress_data(compress_data(data));
  return back && *back == data;
}

int main() {
  std::printf("Running compression tests...\n\n");

  // Repetitive data has to shrink by a lot, not by a little. Measured
  // 114x, 5x and 10x when this landed; the bars keep room for a matcher
  // tweak while still catching stored blocks coming back.
  std::string repetitive;
  for (int i = 0; i < 2000; i++)
    repetitive += "afterhours world snapshot entity component position ";
  CHECK(compress_data(to_bytes(repetitive)).size() < repetitive.size() / 20);
  const std::string text = text_like(65536);
  CHECK(compress_data(to_bytes(text)).size() < text.size() / 3);
  Bytes world;
  for (int e = 0; e < 2000; e++) {
    world.insert(world.end(), 8, 0);
    world.push_back(static_cast<std::uint8_t>(e));
    world.push_back(static_cast<std::uint8_t>(e >> 8));
    world.insert(world.end(), 2, 0);
    const std::string name = "customer_" + std::to_string(e % 16);
    world.insert(world.end(), name.begin(), name.end());
    world.push_back(0);
    for (int k = 0; k < 24; k++)
      world.push_back(static_cast<std::uint8_t>((e * k) & 7));
  }
  CHECK(compress_data(world).size() < world.size() / 5);

  // Incompressible data falls back to stored blocks, whose cost is exact.
  for (size_t n : {size_t{1}, size_t{100}, size_t{65535}, size_t{65536},
                   size_t{200000}}) {
    const Bytes data = random_bytes(n);
    const size_t bound = n + 5 * ((n + 65534) / 65535);
    CHECK(compress_data(data).size() <= bound);
    CHECK(round_trips(data));
  }

  for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{3}, size_t{257},
                   size_t{258}, size_t{259}, size_t{516}, size_t{4096},
                   size_t{65535}, size_t{65536}, size_t{131072}}) {
    Bytes data(n);
    for (size_t i = 0; i < n; i++)
      data[i] = static_cast<std::uint8_t>((i / 64 + i % 13) & 0xff);
    CHECK(round_trips(data));
  }
  Bytes big;
  for (int block = 0; block < 16; block++) {
    const Bytes chunk = block % 2 ? random_bytes(65536, block)
                                    : to_bytes(text_like(65536));
    big.insert(big.end(), chunk.begin(), chunk.end());
  }
  CHECK(big.size() > (size_t{1} << 20));
  CHECK(round_trips(big));
  CHECK(round_trips(Bytes(1000000, 0)));
  Bytes all_values;
  for (int repeat = 0; repeat < 40; repeat++)
    for (int i = 0; i < 256; i++)
      all_values.push_back(static_cast<std::uint8_t>(i));
  CHECK(round_trips(all_values));

  // A match at exactly the 32 KiB window edge is legal and taken; one
  // byte further is not, and the data still comes back.
  for (size_t gap : {size_t{32768}, size_t{32769}}) {
    Bytes data = random_bytes(200, 7);
    data.resize(gap, 0);
    const Bytes again = random_bytes(200, 7);
    data.insert(data.end(), again.begin(), again.end());
    CHECK(round_trips(data));
    if (gap == 32768)
      CHECK(compress_data(data).size() < 600);
  }

  // Bytes the old stored-only compressor wrote. These are literals on
  // purpose: generating them here would test the new code against itself.
  const Bytes old_single = {1,   20,  0,   235, 255, 104, 101, 108, 108,
                            111, 44,  32,  115, 116, 111, 114, 101, 100,
                            32,  98,  108, 111, 99,  107, 115};
  auto old = decompress_data(old_single);
  CHECK(old && *old == to_bytes("hello, stored blocks"));
  const Bytes old_two = {0, 3, 0, 252, 255, 97, 98, 99, 1,
                         4, 0, 251, 255, 100, 101, 102, 103};
  auto old2 = decompress_data(old_two);
  CHECK(old2 && *old2 == to_bytes("abcdefg"));
  auto old_empty = decompress_data(Bytes{1, 0, 0, 255, 255});
  CHECK(old_empty && old_empty->empty());

  // zlib's own output at level 6, dynamic Huffman and wrapper included.
  const Bytes zlib_fixture = {120, 156, 203, 72,  205, 201, 201, 87,  40, 74,
                              172, 204, 201, 76,  82,  72,  204, 75,  81, 168,
                              2,   50,  116, 20,  50,  192, 194, 25,  163, 146,
                              163, 146, 132, 37,  1,   132, 123, 207, 29};
  std::string expected;
  for (int i = 0; i < 20; i++)
    expected += "hello raylib and zlib, hello ";
  auto from_zlib = decompress_data(zlib_fixture);
  CHECK(from_zlib && *from_zlib == to_bytes(expected));

  // Corruption is refused, never crashed on and never half-accepted.
  CHECK(!decompress_data(Bytes{}));
  CHECK(!decompress_data(Bytes{0x07})); // reserved block type 3
  Bytes bad_nlen = old_single;
  bad_nlen[3] ^= 1;
  CHECK(!decompress_data(bad_nlen));
  Bytes trailing = compress_data(to_bytes(text_like(2000)));
  trailing.push_back(0);
  CHECK(!decompress_data(trailing));
  CHECK(!decompress_data(Bytes{115, 4, 66, 0})); // match distance too far
  CHECK(!decompress_data(Bytes{27, 3, 0}));      // literal symbol 286
  Bytes bad_adler = zlib_fixture;
  bad_adler.back() ^= 1;
  CHECK(!decompress_data(bad_adler));
  Bytes preset_dict = zlib_fixture;
  preset_dict[1] = 0x20;
  CHECK(!decompress_data(preset_dict));

  // Every prefix of a real stream, and every single-byte corruption.
  const Bytes small = to_bytes(text_like(3000));
  const Bytes stream = compress_data(small);
  int prefixes_accepted = 0;
  for (size_t i = 0; i < stream.size(); i++)
    if (decompress_data(std::span<const std::uint8_t>(stream.data(), i)))
      prefixes_accepted++;
  CHECK(prefixes_accepted == 0);
  int corrupt_same = 0;
  for (size_t i = 0; i < stream.size(); i++) {
    Bytes corrupt = stream;
    corrupt[i] ^= 0xff;
    auto back = decompress_data(corrupt);
    if (back && *back == small)
      corrupt_same++;
  }
  CHECK(corrupt_same == 0);

  // The cap is exact, and it stops stored blocks as well as matches.
  const Bytes bomb = compress_data(Bytes(1000000, 0));
  CHECK(bomb.size() < 10000);
  CHECK(!decompress_data(bomb, 1024));
  CHECK(!decompress_data(bomb, 999999));
  auto exact = decompress_data(bomb, 1000000);
  CHECK(exact && exact->size() == 1000000);
  const Bytes stored = compress_data(random_bytes(70000));
  CHECK(!decompress_data(stored, 69999));
  CHECK(decompress_data(stored, 70000).has_value());
  CHECK(!decompress_data(zlib_fixture, 10));
  auto empty = decompress_data(compress_data(Bytes{}), 0);
  CHECK(empty && empty->empty());

  std::printf("\n%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

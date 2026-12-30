#pragma once

// Raw DEFLATE (RFC 1951) compression, byte-compatible with raylib's
// CompressData/DecompressData (which emit raw DEFLATE, not the zlib
// wrapper): data written by either implementation reads back through
// the other. The compressor emits stored (uncompressed) blocks — valid
// DEFLATE, larger than raylib's output; the inflater handles stored,
// fixed-Huffman and dynamic-Huffman blocks. Zlib-wrapped input is also
// accepted (header + Adler-32 verified) for interop with zlib writers.

#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

namespace afterhours {

namespace detail_deflate {

inline std::uint32_t adler32(std::span<const std::uint8_t> data) {
  std::uint32_t a = 1, b = 0;
  for (std::uint8_t byte : data) {
    a = (a + byte) % 65521;
    b = (b + a) % 65521;
  }
  return (b << 16) | a;
}

struct BitReader {
  std::span<const std::uint8_t> data;
  size_t pos = 0;
  std::uint32_t bitbuf = 0;
  int bitcnt = 0;
  bool ok = true;

  std::uint32_t bits(int n) {
    while (bitcnt < n) {
      if (pos >= data.size()) {
        ok = false;
        return 0;
      }
      bitbuf |= static_cast<std::uint32_t>(data[pos++]) << bitcnt;
      bitcnt += 8;
    }
    const std::uint32_t v = bitbuf & ((1u << n) - 1u);
    bitbuf >>= n;
    bitcnt -= n;
    return v;
  }
  void align_byte() {
    const int drop = bitcnt % 8;
    bitbuf >>= drop;
    bitcnt -= drop;
  }
};

struct Huffman {
  // Canonical Huffman decode table: counts per code length + offsets.
  std::uint16_t counts[16] = {};
  std::vector<std::uint16_t> symbols;

  bool build(const std::uint8_t *lengths, int n) {
    std::memset(counts, 0, sizeof(counts));
    for (int i = 0; i < n; i++)
      counts[lengths[i]]++;
    if (counts[0] == n)
      return false; // no codes
    int left = 1;
    for (int len = 1; len < 16; len++) {
      left <<= 1;
      left -= counts[len];
      if (left < 0)
        return false; // over-subscribed
    }
    std::uint16_t offs[16] = {};
    std::uint16_t next = 0;
    for (int len = 1; len < 16; len++) {
      offs[len] = next;
      next = static_cast<std::uint16_t>(next + counts[len]);
    }
    symbols.assign(n, 0);
    for (int i = 0; i < n; i++)
      if (lengths[i] != 0)
        symbols[offs[lengths[i]]++] = static_cast<std::uint16_t>(i);
    return true;
  }

  int decode(BitReader &br) const {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++) {
      code |= static_cast<int>(br.bits(1));
      const int count = counts[len];
      if (code - first < count)
        return symbols[static_cast<size_t>(index + (code - first))];
      index += count;
      first = (first + count) << 1;
      code <<= 1;
    }
    br.ok = false;
    return -1;
  }
};

inline bool inflate_block(BitReader &br, std::vector<std::uint8_t> &out,
                          const Huffman &lit, const Huffman &dist) {
  static const int LEN_BASE[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17,
                                 19, 23, 27, 31, 35, 43, 51, 59, 67, 83,
                                 99, 115, 131, 163, 195, 227, 258};
  static const int LEN_EXTRA[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2,
                                  2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static const int DIST_BASE[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49,
                                  65, 97, 129, 193, 257, 385, 513, 769, 1025,
                                  1537, 2049, 3073, 4097, 6145, 8193, 12289,
                                  16385, 24577};
  static const int DIST_EXTRA[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5,
                                   6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11,
                                   12, 12, 13, 13};
  while (br.ok) {
    const int sym = lit.decode(br);
    if (sym < 0)
      return false;
    if (sym == 256)
      return true;
    if (sym < 256) {
      out.push_back(static_cast<std::uint8_t>(sym));
      continue;
    }
    const int li = sym - 257;
    if (li >= 29)
      return false;
    const int length = LEN_BASE[li] + static_cast<int>(br.bits(LEN_EXTRA[li]));
    const int dsym = dist.decode(br);
    if (dsym < 0 || dsym >= 30)
      return false;
    const int distance =
        DIST_BASE[dsym] + static_cast<int>(br.bits(DIST_EXTRA[dsym]));
    if (distance > static_cast<int>(out.size()))
      return false;
    for (int i = 0; i < length; i++)
      out.push_back(out[out.size() - static_cast<size_t>(distance)]);
  }
  return false;
}

inline bool inflate(std::span<const std::uint8_t> deflate,
                    std::vector<std::uint8_t> &out) {
  BitReader br{deflate};
  while (br.ok) {
    const std::uint32_t bfinal = br.bits(1);
    const std::uint32_t btype = br.bits(2);
    if (!br.ok)
      return false;
    if (btype == 0) {
      br.align_byte();
      if (br.pos + 4 > deflate.size())
        return false;
      const std::uint32_t len = deflate[br.pos] |
                                (static_cast<std::uint32_t>(deflate[br.pos + 1]) << 8);
      br.pos += 4; // len + nlen (nlen one-complement not verified)
      br.bitbuf = 0;
      br.bitcnt = 0;
      if (br.pos + len > deflate.size())
        return false;
      out.insert(out.end(), deflate.begin() + static_cast<std::ptrdiff_t>(br.pos),
                 deflate.begin() + static_cast<std::ptrdiff_t>(br.pos + len));
      br.pos += len;
    } else if (btype == 1 || btype == 2) {
      Huffman lit, dist;
      if (btype == 1) {
        std::uint8_t lit_len[288];
        for (int i = 0; i < 144; i++) lit_len[i] = 8;
        for (int i = 144; i < 256; i++) lit_len[i] = 9;
        for (int i = 256; i < 280; i++) lit_len[i] = 7;
        for (int i = 280; i < 288; i++) lit_len[i] = 8;
        std::uint8_t dist_len[32];
        for (int i = 0; i < 32; i++) dist_len[i] = 5;
        if (!lit.build(lit_len, 288) || !dist.build(dist_len, 32))
          return false;
      } else {
        static const int ORDER[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                    11, 4, 12, 3, 13, 2, 14, 1, 15};
        const int hlit = static_cast<int>(br.bits(5)) + 257;
        const int hdist = static_cast<int>(br.bits(5)) + 1;
        const int hclen = static_cast<int>(br.bits(4)) + 4;
        if (hlit > 288 || hdist > 32)
          return false;
        std::uint8_t clen[19] = {};
        for (int i = 0; i < hclen; i++)
          clen[ORDER[i]] = static_cast<std::uint8_t>(br.bits(3));
        Huffman ch;
        if (!ch.build(clen, 19))
          return false;
        std::uint8_t lengths[320] = {};
        const int total = hlit + hdist;
        for (int i = 0; i < total;) {
          const int sym = ch.decode(br);
          if (sym < 0)
            return false;
          if (sym < 16) {
            lengths[i++] = static_cast<std::uint8_t>(sym);
          } else if (sym == 16) {
            if (i == 0)
              return false;
            const int prev = lengths[i - 1];
            const int repeat = 3 + static_cast<int>(br.bits(2));
            if (repeat > total - i)
              return false;
            for (int k = 0; k < repeat; k++)
              lengths[i++] = static_cast<std::uint8_t>(prev);
          } else if (sym == 17) {
            i += 3 + static_cast<int>(br.bits(3));
          } else {
            i += 11 + static_cast<int>(br.bits(7));
          }
          if (i > total)
            return false;
        }
        if (!lit.build(lengths, hlit) || !dist.build(lengths + hlit, hdist))
          return false;
      }
      if (!inflate_block(br, out, lit, dist))
        return false;
    } else {
      return false;
    }
    if (bfinal)
      return true;
  }
  return false;
}

} // namespace detail_deflate

// Raw DEFLATE stream of stored blocks (max 65535 bytes each), matching
// raylib CompressData's format.
inline std::vector<std::uint8_t>
compress_data(std::span<const std::uint8_t> data) {
  std::vector<std::uint8_t> out;
  out.reserve(data.size() + data.size() / 65535 * 5 + 5);
  size_t pos = 0;
  do {
    const size_t chunk = std::min<size_t>(65535, data.size() - pos);
    const bool last = pos + chunk >= data.size();
    out.push_back(last ? 0x01 : 0x00); // BFINAL + stored, byte-aligned
    out.push_back(static_cast<std::uint8_t>(chunk & 0xff));
    out.push_back(static_cast<std::uint8_t>((chunk >> 8) & 0xff));
    const std::uint16_t nlen = static_cast<std::uint16_t>(~chunk);
    out.push_back(static_cast<std::uint8_t>(nlen & 0xff));
    out.push_back(static_cast<std::uint8_t>((nlen >> 8) & 0xff));
    out.insert(out.end(),
               data.begin() + static_cast<std::ptrdiff_t>(pos),
               data.begin() + static_cast<std::ptrdiff_t>(pos + chunk));
    pos += chunk;
  } while (pos < data.size());
  return out;
}

// Inflates a raw DEFLATE stream (stored/fixed/dynamic blocks), as
// raylib CompressData emits. Zlib-wrapped input (CMF/FLG header +
// Adler-32 trailer) is also accepted and its checksum verified.
// Returns nullopt on corruption.
inline std::optional<std::vector<std::uint8_t>>
decompress_data(std::span<const std::uint8_t> data) {
  if (data.empty())
    return std::nullopt;
  const bool zlib_wrapped =
      data.size() >= 6 && (data[0] & 0x0f) == 8 &&
      ((data[0] << 8) + data[1]) % 31 == 0;
  std::vector<std::uint8_t> out;
  if (zlib_wrapped) {
    if (!detail_deflate::inflate(data.subspan(2, data.size() - 6), out))
      return std::nullopt;
    const size_t n = data.size();
    const std::uint32_t expected =
        (static_cast<std::uint32_t>(data[n - 4]) << 24) |
        (static_cast<std::uint32_t>(data[n - 3]) << 16) |
        (static_cast<std::uint32_t>(data[n - 2]) << 8) |
        static_cast<std::uint32_t>(data[n - 1]);
    if (detail_deflate::adler32(out) != expected)
      return std::nullopt;
    return out;
  }
  if (!detail_deflate::inflate(data, out))
    return std::nullopt;
  return out;
}

} // namespace afterhours

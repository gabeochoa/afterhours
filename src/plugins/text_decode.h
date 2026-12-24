#pragma once

#include "ui/text_units.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

namespace afterhours {

enum struct TextEncoding { Auto, UTF8, UTF16LE, UTF16BE };

inline const char *to_string(TextEncoding encoding) {
  switch (encoding) {
  case TextEncoding::Auto:
    return "Auto";
  case TextEncoding::UTF8:
    return "UTF-8";
  case TextEncoding::UTF16LE:
    return "UTF-16 LE";
  case TextEncoding::UTF16BE:
    return "UTF-16 BE";
  }
  return "UTF-8";
}

struct DecodeTextOptions {
  TextEncoding encoding = TextEncoding::Auto;
  bool sniff_utf16_without_bom = false;
};

struct DecodedText {
  std::string text;
  TextEncoding encoding = TextEncoding::UTF8;
  bool had_bom = false;
  bool malformed = false;
  bool has_nul = false;
  size_t replacements = 0;

  [[nodiscard]] bool binary() const { return has_nul; }
};

class TextDecoder {
public:
  explicit TextDecoder(DecodeTextOptions options = {}) : options(options) {}

  std::string push(std::string_view chunk) {
    pending += chunk;
    if (!decided && !decide(false))
      return {};
    return drain(false);
  }

  DecodedText finish(std::string_view last = {}) {
    std::string text = push(last);
    if (!decided)
      decide(true);
    text += drain(true);
    DecodedText out;
    out.text = std::move(text);
    out.encoding = encoding;
    out.had_bom = had_bom;
    out.malformed = replacements > 0;
    out.has_nul = has_nul;
    out.replacements = replacements;
    return out;
  }

  [[nodiscard]] bool encoding_decided() const { return decided; }
  [[nodiscard]] TextEncoding decided_encoding() const { return encoding; }

private:
  static constexpr std::string_view UTF8_BOM = "\xEF\xBB\xBF";
  static constexpr std::string_view UTF16LE_BOM = "\xFF\xFE";
  static constexpr std::string_view UTF16BE_BOM = "\xFE\xFF";
  static constexpr size_t SNIFF_BYTES = 512;

  static bool could_be(std::string_view bytes, std::string_view bom) {
    return bom.starts_with(bytes.substr(0, std::min(bytes.size(), bom.size())));
  }

  static bool looks_utf16(std::string_view bytes, bool little_endian) {
    const size_t pairs = std::min(bytes.size() / 2, size_t{256});
    if (pairs < 4)
      return false;
    size_t zeros = 0;
    for (size_t i = 0; i < pairs; ++i)
      zeros += bytes[i * 2 + (little_endian ? 1 : 0)] == '\0';
    return zeros * 4 >= pairs * 3;
  }

  void settle(TextEncoding chosen, size_t bom_bytes) {
    encoding = chosen;
    had_bom = bom_bytes > 0;
    pending.erase(0, bom_bytes);
    decided = true;
  }

  bool decide(bool final) {
    const std::string_view bytes = pending;
    if (options.encoding != TextEncoding::Auto) {
      const std::string_view bom = options.encoding == TextEncoding::UTF8
                                       ? UTF8_BOM
                                   : options.encoding == TextEncoding::UTF16LE
                                       ? UTF16LE_BOM
                                       : UTF16BE_BOM;
      if (!final && bytes.size() < bom.size() && could_be(bytes, bom))
        return false;
      settle(options.encoding, bytes.starts_with(bom) ? bom.size() : 0);
      return true;
    }
    if (!final && bytes.size() < UTF8_BOM.size() &&
        (could_be(bytes, UTF8_BOM) || could_be(bytes, UTF16LE_BOM) ||
         could_be(bytes, UTF16BE_BOM)))
      return false;
    if (bytes.starts_with(UTF8_BOM)) {
      settle(TextEncoding::UTF8, UTF8_BOM.size());
      return true;
    }
    if (bytes.starts_with(UTF16LE_BOM)) {
      settle(TextEncoding::UTF16LE, UTF16LE_BOM.size());
      return true;
    }
    if (bytes.starts_with(UTF16BE_BOM)) {
      settle(TextEncoding::UTF16BE, UTF16BE_BOM.size());
      return true;
    }
    if (options.sniff_utf16_without_bom) {
      if (!final && bytes.size() < SNIFF_BYTES)
        return false;
      if (looks_utf16(bytes, true)) {
        settle(TextEncoding::UTF16LE, 0);
        return true;
      }
      if (looks_utf16(bytes, false)) {
        settle(TextEncoding::UTF16BE, 0);
        return true;
      }
    }
    settle(TextEncoding::UTF8, 0);
    return true;
  }

  void replaced(std::string &out) {
    out += "\xEF\xBF\xBD";
    ++replacements;
  }

  void emitted(std::string_view text) {
    has_nul = has_nul || text.find('\0') != std::string_view::npos;
  }

  std::string drain(bool final) {
    return encoding == TextEncoding::UTF8 ? drain_utf8(final)
                                           : drain_utf16(final);
  }

  std::string drain_utf8(bool final) {
    std::string out;
    size_t i = 0;
    while (i < pending.size()) {
      bool valid = false;
      const size_t n = ui::text_units_detail::utf8_unit_length(pending, i, valid);
      const unsigned char lead = static_cast<unsigned char>(pending[i]);
      const size_t want = lead >= 0xF0   ? 4
                          : lead >= 0xE0 ? 3
                          : lead >= 0xC2 ? 2
                                         : 1;
      if (!final && !valid && n == pending.size() - i && want > n)
        break;
      if (valid) {
        emitted(std::string_view(pending).substr(i, n));
        out += std::string_view(pending).substr(i, n);
      } else {
        replaced(out);
      }
      i += n;
    }
    pending.erase(0, i);
    return out;
  }

  std::uint16_t unit_at(size_t i) const {
    const auto first = static_cast<unsigned char>(pending[i]);
    const auto second = static_cast<unsigned char>(pending[i + 1]);
    return encoding == TextEncoding::UTF16LE
               ? static_cast<std::uint16_t>(first | (second << 8))
               : static_cast<std::uint16_t>((first << 8) | second);
  }

  std::string drain_utf16(bool final) {
    std::string out;
    size_t i = 0;
    while (i + 1 < pending.size()) {
      const std::uint16_t unit = unit_at(i);
      if (unit >= 0xD800 && unit <= 0xDBFF) {
        if (i + 3 >= pending.size() && !final)
          break;
        if (i + 3 < pending.size()) {
          const std::uint16_t next = unit_at(i + 2);
          if (next >= 0xDC00 && next <= 0xDFFF) {
            const std::uint32_t cp =
                0x10000 + (((unit - 0xD800) << 10) | (next - 0xDC00));
            out += ui::codepoint_to_utf8(cp);
            i += 4;
            continue;
          }
        }
        replaced(out);
        i += 2;
        continue;
      }
      if (unit >= 0xDC00 && unit <= 0xDFFF) {
        replaced(out);
      } else {
        has_nul = has_nul || unit == 0;
        out += ui::codepoint_to_utf8(unit);
      }
      i += 2;
    }
    if (final && i < pending.size()) {
      replaced(out);
      i = pending.size();
    }
    pending.erase(0, i);
    return out;
  }

  DecodeTextOptions options;
  std::string pending;
  TextEncoding encoding = TextEncoding::UTF8;
  bool decided = false;
  bool had_bom = false;
  bool has_nul = false;
  size_t replacements = 0;
};

inline DecodedText decode_text(std::string_view bytes,
                               DecodeTextOptions options = {}) {
  return TextDecoder(options).finish(bytes);
}

} // namespace afterhours

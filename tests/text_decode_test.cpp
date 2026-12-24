#include <afterhours/src/plugins/text_decode.h>

#include <cstdio>
#include <string>

using namespace afterhours;
using namespace std::string_literals;

namespace {
int run = 0;
int passed = 0;
void check(bool ok, const char *what) {
  ++run;
  if (ok)
    ++passed;
  else
    std::fprintf(stderr, "  FAIL: %s\n", what);
}
const std::string REPLACEMENT = "\xEF\xBF\xBD";
const std::string GRIN = "\xF0\x9F\x98\x80";
} // namespace

int main() {
  const auto plain = decode_text("hello \xC3\xA9\n");
  check(plain.text == "hello \xC3\xA9\n" && plain.encoding == TextEncoding::UTF8 &&
            !plain.malformed && !plain.had_bom && !plain.binary(),
        "plain UTF-8 passes through reported as itself");

  const auto bom8 = decode_text("\xEF\xBB\xBFhi");
  check(bom8.text == "hi" && bom8.had_bom, "UTF-8 BOM is stripped and reported");

  const std::string le = "\xFF\xFEh\0i\0\x3D\xD8\0\xDE"s;
  const auto decoded_le = decode_text(le);
  check(decoded_le.encoding == TextEncoding::UTF16LE && decoded_le.had_bom,
        "LE BOM selects UTF-16 LE");
  check(decoded_le.text == "hi" + GRIN, "LE surrogate pair decodes");
  check(!decoded_le.has_nul, "UTF-16 zero bytes are not NUL text");

  const std::string be = "\xFE\xFF\0h\0i\xD8\x3D\xDE\0"s;
  const auto decoded_be = decode_text(be);
  check(decoded_be.encoding == TextEncoding::UTF16BE &&
            decoded_be.text == "hi" + GRIN,
        "BE BOM and surrogate pair decode");

  const auto forced = decode_text(le, {.encoding = TextEncoding::UTF8});
  check(forced.encoding == TextEncoding::UTF8 && forced.malformed,
        "explicit encoding wins over a foreign BOM");
  const auto forced_le =
      decode_text("h\0i\0"s, {.encoding = TextEncoding::UTF16LE});
  check(forced_le.text == "hi" && !forced_le.had_bom,
        "explicit UTF-16 needs no BOM");

  const std::string bomless = "h\0e\0l\0l\0o\0 \0w\0o\0r\0l\0d\0"s;
  check(decode_text(bomless).encoding == TextEncoding::UTF8,
        "UTF-16 is not guessed by default");
  const auto sniffed =
      decode_text(bomless, {.sniff_utf16_without_bom = true});
  check(sniffed.encoding == TextEncoding::UTF16LE &&
            sniffed.text == "hello world",
        "opt-in sniffing finds BOM-less UTF-16");

  const auto bad8 = decode_text("a\xC3\x28\xE0\x80\x80z");
  check(bad8.malformed && bad8.replacements == 4 &&
            bad8.text == "a" + REPLACEMENT + "(" + REPLACEMENT + REPLACEMENT + REPLACEMENT + "z",
        "malformed UTF-8 replaces the maximal subpart and counts it");
  check(ui::is_valid_utf8(bad8.text), "decoded text is always valid UTF-8");

  const auto lone = decode_text("\xFF\xFE\x3D\xD8h\0\x00\xDE"s);
  check(lone.malformed && lone.replacements == 2 &&
            lone.text == REPLACEMENT + "h" + REPLACEMENT,
        "unmatched surrogates are replaced, neighbours kept");
  const auto odd = decode_text("\xFF\xFEh\0x"s);
  check(odd.text == "h" + REPLACEMENT && odd.malformed,
        "an odd trailing UTF-16 byte is malformed, not dropped");

  const auto nul = decode_text(std::string("a\0b", 3));
  check(nul.has_nul && nul.binary() && nul.text.size() == 3,
        "NUL is reported and kept");
  const auto nul16 = decode_text("\xFF\xFEh\0\0\0"s);
  check(nul16.has_nul && nul16.text.size() == 2, "a U+0000 unit is NUL text");
  check(decode_text("").text.empty() && !decode_text("").malformed,
        "empty input is empty text");
  check(std::string(to_string(TextEncoding::UTF16BE)) == "UTF-16 BE",
        "encodings have display names");

  TextDecoder split_bom;
  check(split_bom.push("\xFF").empty() && !split_bom.encoding_decided(),
        "a split BOM decides nothing yet");
  std::string streamed = split_bom.push("\xFEh");
  streamed += split_bom.push(std::string("\0\x3D", 2));
  streamed += split_bom.push(std::string("\xD8\0", 2));
  const auto split_done = split_bom.finish("\xDE");
  check(streamed + split_done.text == "h" + GRIN,
        "split BOM, code unit and surrogate pair survive chunking");
  check(split_done.encoding == TextEncoding::UTF16LE && split_done.had_bom &&
            !split_done.malformed,
        "streamed report matches the one-shot report");

  TextDecoder split8;
  std::string text8 = split8.push("caf\xC3");
  check(text8 == "caf", "a split UTF-8 sequence is held, not replaced");
  text8 += split8.push("\xA9 \xF0\x9F");
  const auto done8 = split8.finish("\x98\x80");
  check(text8 + done8.text == "caf\xC3\xA9 " + GRIN && !done8.malformed,
        "split UTF-8 sequences complete across chunks");

  TextDecoder truncated;
  (void)truncated.push("caf\xC3");
  const auto cut = truncated.finish();
  check(cut.text == REPLACEMENT && cut.malformed,
        "finish replaces a sequence that never completed");

  TextDecoder bytewise({.sniff_utf16_without_bom = true});
  std::string slow;
  for (char c : bomless)
    slow += bytewise.push(std::string_view(&c, 1));
  slow += bytewise.finish().text;
  check(slow == "hello world", "sniffing still works a byte at a time");

  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

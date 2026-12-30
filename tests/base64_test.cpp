#include <afterhours/src/base64.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {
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

int main() {
  using namespace afterhours;

  // RFC 4648 vectors.
  check(base64_encode("") == "" && base64_encode("f") == "Zg==" &&
            base64_encode("fo") == "Zm8=" && base64_encode("foo") == "Zm9v" &&
            base64_encode("foobar") == "Zm9vYmFy",
        "text encodes as RFC 4648 says");
  check(base64_decode("Zm9vYmFy") == "foobar" &&
            base64_decode("Zg==") == "f" && base64_decode("") == "",
        "and decodes back");

  std::string binary;
  for (int i = 0; i < 256; i++)
    binary.push_back(static_cast<char>(i));
  check(base64_decode(base64_encode(binary)) == binary,
        "every byte survives, NUL included");
  const std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', 0, 255};
  check(base64_encode(png) ==
            base64_encode(std::string_view("\x89"
                                           "PNG\0\xff",
                                           6)),
        "the byte span MCP hands over encodes the same");
  check(base64_encode(std::span<const std::uint8_t>{}).empty(),
        "an empty span is an empty string");

  check(!base64_decode("Zm9"), "a length that is not a multiple of 4");
  check(!base64_decode("Zm9*"), "a character outside the alphabet");
  check(!base64_decode(std::string_view("Zm\0v", 4)), "an embedded NUL");
  check(!base64_decode("Z===") && !base64_decode("===="),
        "padding where data belongs");
  check(!base64_decode("Zg=A"), "data after padding");
  check(!base64_decode("Zg==Zg=="), "padding before the end");

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}

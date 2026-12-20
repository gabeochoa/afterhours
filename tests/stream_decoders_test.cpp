#include <afterhours/src/plugins/stream_decoders.h>

#include <cstdio>
#include <random>
#include <string>
#include <vector>

using namespace afterhours::stream;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

template <typename Decoder, typename Message>
static std::vector<Message> decode_in_chunks(const std::string &bytes,
                                             const std::vector<std::size_t> &cuts) {
  Decoder decoder;
  std::vector<Message> out;
  std::size_t at = 0;
  for (std::size_t cut : cuts) {
    decoder.feed(std::string_view(bytes).substr(at, cut - at));
    at = cut;
    while (auto message = decoder.next())
      out.push_back(std::move(*message));
  }
  if constexpr (requires { decoder.finish(); })
    decoder.finish();
  while (auto message = decoder.next())
    out.push_back(std::move(*message));
  check(decoder.error().empty(), "decoder.error().empty()", __LINE__);
  return out;
}

// Whole, byte by byte, every single split, and seeded random splits all
// have to produce the same messages.
template <typename Decoder, typename Message>
static void torture(const std::string &bytes) {
  const auto whole = decode_in_chunks<Decoder, Message>(bytes, {bytes.size()});
  CHECK(!whole.empty());
  std::vector<std::size_t> each;
  for (std::size_t i = 1; i <= bytes.size(); ++i)
    each.push_back(i);
  CHECK((decode_in_chunks<Decoder, Message>(bytes, each) == whole));
  for (std::size_t split = 0; split <= bytes.size(); ++split)
    CHECK((decode_in_chunks<Decoder, Message>(bytes, {split, bytes.size()}) ==
           whole));
  std::mt19937 rng(1219);
  for (int trial = 0; trial < 60; ++trial) {
    std::vector<std::size_t> cuts;
    std::size_t at = 0;
    while (at < bytes.size()) {
      at = std::min(bytes.size(), at + 1 + rng() % 17);
      cuts.push_back(at);
    }
    CHECK((decode_in_chunks<Decoder, Message>(bytes, cuts) == whole));
  }
}

int main() {
  const std::string sse =
      ": heartbeat\r\n"
      "\r\n"
      "retry: 2500\r\n"
      "event: delta\r\n"
      "id: 41\r\n"
      "data: {\"text\":\r\n"
      "data: \"hi\"}\r\n"
      "\r\n"
      "data: plain\r"
      "\r"
      "unknown: field\n"
      "event\n"
      "data:  spaced\n"
      "id: 42\n"
      "\n"
      "data:\n"
      "\n";
  torture<SSEDecoder, SSEEvent>(sse);
  {
    SSEDecoder decoder;
    decoder.feed(sse);
    const auto first = decoder.next();
    CHECK(first && first->type == "delta");
    CHECK(first && first->data == "{\"text\":\n\"hi\"}");
    CHECK(first && first->id == "41");
    CHECK(first && first->retry_ms == 2500);
    const auto second = decoder.next();
    CHECK(second && second->type == "message" && second->data == "plain");
    CHECK(second && second->id == "41");
    const auto third = decoder.next();
    CHECK(third && third->data == " spaced" && third->id == "42");
    CHECK(!decoder.next());
    CHECK(decoder.retry_ms() == 2500);
    CHECK(decoder.last_id() == "42");
  }
  {
    SSEDecoder decoder;
    decoder.feed("retry: soon\ndata: x\n\n");
    CHECK(decoder.next().has_value());
    CHECK(!decoder.retry_ms());
    SSEDecoder small(8);
    small.feed("data: 123456789\n\n");
    CHECK(!small.next());
    CHECK(small.error() == "event too large");
    small.feed("data: ok\n\n");
    CHECK(!small.next());
  }

  const std::string json =
      frame_content_length("{\"jsonrpc\":\"2.0\",\"id\":1}") +
      "content-type: application/vscode-jsonrpc; charset=utf-8\r\n"
      "Content-Length: 5\r\n\r\nhello" +
      frame_content_length("") + frame_content_length("{\"a\":\"\r\n\r\n\"}");
  torture<ContentLengthDecoder, std::string>(json);
  for (const std::string &bad :
       {std::string("Content-Length: 12x\r\n\r\n{}"),
        std::string("Content-Length: -1\r\n\r\n{}"),
        std::string("Content-Length:\r\n\r\n{}"),
        std::string("Content-Type: json\r\n\r\n{}"),
        std::string("nonsense\r\n\r\n{}"),
        std::string("Content-Length: 2\r\nContent-Length: 3\r\n\r\n{}"),
        std::string("Content-Length: 99999999999999999999\r\n\r\n{}")}) {
    ContentLengthDecoder decoder;
    decoder.feed(bad);
    CHECK(!decoder.next());
    CHECK(!decoder.error().empty());
  }
  {
    ContentLengthDecoder small(4);
    small.feed(frame_content_length("12345"));
    CHECK(!small.next());
    CHECK(small.error() == "message too large");
    ContentLengthDecoder header;
    header.feed(std::string(9000, 'x'));
    CHECK(!header.next());
    CHECK(header.error() == "header too long");
    ContentLengthDecoder partial;
    partial.feed("Content-Length: 5\r\n\r\nhe");
    CHECK(!partial.next());
    CHECK(partial.error().empty());
    partial.feed("llo");
    CHECK(partial.next() == std::optional<std::string>("hello"));
  }

  const std::string lines = "\n{\"id\":1}\r\n\n{\"id\":2}\nplain text\n";
  torture<NewlineDecoder, std::string>(lines);
  CHECK(!frame_newline("two\nlines"));
  CHECK(frame_newline("{}") == std::optional<std::string>("{}\n"));
  {
    NewlineDecoder small(4);
    small.feed("12345");
    CHECK(!small.next());
    CHECK(small.error() == "message too large");
  }

  const ReconnectPolicy policy;
  CHECK(policy.delay_for(1) == 1000);
  CHECK(policy.delay_for(2) == 2000);
  CHECK(policy.delay_for(5) == 16000);
  CHECK(!policy.delay_for(6));
  CHECK(!policy.delay_for(0));
  CHECK(policy.delay_for(1, 2500) == 2500);
  CHECK(policy.delay_for(3, 2500) == 10000);
  const ReconnectPolicy capped{.max_attempts = 20,
                               .initial_delay_ms = 2000,
                               .max_delay_ms = 60000};
  CHECK(capped.delay_for(6) == 60000);
  CHECK(capped.delay_for(20) == 60000);

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

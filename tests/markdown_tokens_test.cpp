#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <afterhours/src/plugins/code_lexer.h>
#include <afterhours/src/plugins/markdown.h>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const std::string &what) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static std::string joined(const std::vector<code_lexer::Token> &tokens) {
  std::string out;
  for (const auto &t : tokens) out += t.text;
  return out;
}
static bool has(const std::vector<code_lexer::Token> &tokens,
                const std::string &text, code_lexer::TokenKind kind) {
  for (const auto &t : tokens)
    if (t.text == text && t.kind == kind) return true;
  return false;
}

int main() {
  const auto blocks = markdown::parse(
      "# Title here\n\n"
      "A **bold** and *slanted* line with `code` and [a link](docs/x.md \"t\").\n"
      "- first item\n* second\n### Deep\n"
      "![a chart](img/chart.png)\n"
      "| Name | `count` |\n| --- | ---: |\n| a \\| b | 3 |\n"
      "```cpp\nint x = 1; // not **bold**\n```\nafter\n");
  check(blocks.size() == 12, "one block per line, no synthetic blank at the end");
  check(blocks[0].kind == markdown::Kind::Heading && blocks[0].level == 1 &&
            blocks[0].text == "Title here", "a heading loses its hashes");
  check(blocks[1].kind == markdown::Kind::Blank, "a blank line is a block");
  const auto &para = blocks[2];
  check(para.text == "A bold and slanted line with code and a link.",
        "markers come out of the visible text");
  check(para.spans.size() == 4, "four inline spans");
  auto span_text = [&](size_t i) {
    return para.text.substr(para.spans[i].begin, para.spans[i].end - para.spans[i].begin);
  };
  check(span_text(0) == "bold" && para.spans[0].style == markdown::Style::Bold, "bold span");
  check(span_text(1) == "slanted" && para.spans[1].style == markdown::Style::Italic, "italic");
  check(span_text(2) == "code" && para.spans[2].style == markdown::Style::Code, "inline code");
  check(span_text(3) == "a link" && para.spans[3].target == "docs/x.md",
        "a link keeps its target and drops its title");
  check(blocks[3].kind == markdown::Kind::ListItem && blocks[3].text == "first item" &&
            blocks[4].text == "second", "list items carry no bullet glyph");
  check(blocks[5].level == 3 && blocks[5].source_line == 6, "heading depth and line");
  check(blocks[6].kind == markdown::Kind::Image && blocks[6].text == "a chart" &&
            blocks[6].spans[0].target == "img/chart.png", "image alt plus target");
  check(blocks[7].kind == markdown::Kind::Table &&
            blocks[7].cells == std::vector<std::string>{"Name", "count"},
        "table cells lose inline markers");
  check(blocks[8].level == 1, "the header rule is marked");
  check(blocks[9].cells == std::vector<std::string>{"a | b", "3"},
        "an escaped pipe stays in its cell");
  check(blocks[10].kind == markdown::Kind::Code &&
            blocks[10].text == "int x = 1; // not **bold**" &&
            blocks[10].language == "cpp" && blocks[10].spans.empty(),
        "fenced code is raw and remembers its tag");
  check(blocks[11].text == "after", "text resumes after the fence");

  const auto odd = markdown::parse("> a quote\n1. ordered\n####### seven\n#nospace\n");
  check(odd.size() == 4 && odd[0].kind == markdown::Kind::Paragraph &&
            odd[1].kind == markdown::Kind::Paragraph &&
            odd[2].kind == markdown::Kind::Paragraph &&
            odd[3].kind == markdown::Kind::Paragraph,
        "quotes, ordered lists and seven hashes stay paragraphs");
  const auto unclosed = markdown::parse("```py\nx = 1\n# still code\n");
  check(unclosed.size() == 2 && unclosed[1].kind == markdown::Kind::Code &&
            unclosed[1].language == "py", "an unclosed fence runs to the end");
  std::vector<markdown::Span> spans;
  check(markdown::inline_spans("a **bold and `code", spans) == "a **bold and `code" &&
            spans.empty(), "unclosed emphasis and code stay literal");
  spans.clear();
  check(markdown::inline_spans("snake_case_name and _real_ italics", spans) ==
                "snake_case_name and real italics" && spans.size() == 1,
        "an underscore inside a word isn't italics");
  spans.clear();
  check(markdown::inline_spans("[web](https://example.com/x)", spans) == "web" &&
            spans.size() == 1 && spans[0].target == "https://example.com/x",
        "a web link keeps its target");
  spans.clear();
  check(markdown::inline_spans("a [bracket] alone", spans) == "a [bracket] alone",
        "brackets without a target stay");
  check(markdown::parse("").empty(), "an empty document has no blocks");
  check(markdown::parse("a\r\nb\r\n")[0].text == "a", "CRLF doesn't leak into text");
  check(markdown::slug("Title Here! And: more") == "title-here-and-more", "heading anchors");
  check(markdown::is_markdown_path("x.MD") && !markdown::is_markdown_path("x.txt"),
        "markdown paths");

  using code_lexer::TokenKind;
  const std::string source = "const int x = 42; // a \"note\"\nreturn \"s//t\";\n";
  const auto tokens = code_lexer::tokenize(source, "src/a.cpp");
  check(joined(tokens) == source, "tokens concatenate back to the source");
  check(has(tokens, "const", TokenKind::Keyword), "keywords");
  check(has(tokens, "42", TokenKind::Number), "numbers");
  bool comment = false;
  for (const auto &t : tokens)
    comment |= t.kind == TokenKind::Comment && t.text.starts_with("// a");
  check(comment, "a quote inside a comment doesn't open a string");
  check(has(tokens, "\"s//t\"", TokenKind::String),
        "a comment marker inside a string doesn't open a comment");

  code_lexer::State state;
  const auto first = code_lexer::tokenize_line("int a; /* open", code_lexer::Language::Cpp, state);
  const auto second = code_lexer::tokenize_line("still comment */ int b;",
                                                code_lexer::Language::Cpp, state);
  check(joined(first) == "int a; /* open" &&
            has(second, "still comment */", TokenKind::Comment),
        "a block comment survives the line break");
  check(state == code_lexer::State{}, "and the state closes with it");
  code_lexer::tokenize_line("// trailing", code_lexer::Language::Cpp, state);
  check(state == code_lexer::State{}, "a line comment ends at the newline");
  code_lexer::State python;
  code_lexer::tokenize_line("x = '''doc", code_lexer::Language::Python, python);
  check(python.mode == code_lexer::Mode::TripleSingle, "a docstring stays open");
  check(has(code_lexer::tokenize("auto s = R\"(a \" quote)\";", "a.cpp"),
            "R\"(a \" quote)\"", TokenKind::String), "c++ raw strings");
  check(code_lexer::language("Makefile") == code_lexer::Language::Hash &&
            code_lexer::language("a.TSX") == code_lexer::Language::JavaScript &&
            code_lexer::language("a.weird") == code_lexer::Language::Plain,
        "language from a path");
  check(code_lexer::language_from_tag("C++") == code_lexer::Language::Cpp &&
            code_lexer::language_from_tag("klingon") == code_lexer::Language::Plain,
        "language from a fence tag");
  const auto plain = code_lexer::tokenize("const int x;", "a.txt");
  check(plain.size() == 1 && plain[0].kind == TokenKind::Plain,
        "an unknown language gets no keywords");
  check(code_lexer::tokenize("", "a.cpp").empty(), "no tokens for no text");

  for (const char *name : {"src/plugins/markdown.h", "src/plugins/code_lexer.h"}) {
    const std::string path = std::ifstream(name).good() ? name : "../" + std::string(name);
    std::ifstream in(path);
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string body = buffer.str();
    check(!body.empty(), "read " + path);
    check(body.find("#include <afterhours") == std::string::npos &&
              body.find("\"../") == std::string::npos &&
              body.find("Color") == std::string::npos &&
              body.find("raylib") == std::string::npos,
          path + " pulls in no colour or UI");
  }
  printf("markdown_tokens_test: %d/%d\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

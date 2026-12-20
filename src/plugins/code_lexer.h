#pragma once

#include <array>
#include <cctype>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace afterhours::code_lexer {

// A scanner rather than a parser: comment and string dialects, then keywords
// and numbers inside what's left. Code in a transcript or a diff is usually a
// fragment with no valid parse, and a scanner degrades into mostly right
// where a parser degrades into nothing. Tokens carry a kind, never a colour.

enum class Language { Plain, C, Cpp, Python, JavaScript, Json, Hash, Sql, Slash };
enum class Mode { Code, LineComment, BlockComment, Single, Double, Template, TripleSingle, TripleDouble, Raw };
enum class Region { Code, Comment, String };

inline constexpr size_t LOOKAHEAD_SIZE = 24;

struct LanguageRule {
  std::string_view match;
  Language language;
};
inline constexpr LanguageRule LANGUAGE_RULES[] = {
    {".c", Language::C}, {".m", Language::C},
    {".h", Language::Cpp}, {".cc", Language::Cpp}, {".cpp", Language::Cpp}, {".cxx", Language::Cpp},
    {".hpp", Language::Cpp}, {".hh", Language::Cpp}, {".hxx", Language::Cpp}, {".ipp", Language::Cpp},
    {".inl", Language::Cpp}, {".tpp", Language::Cpp}, {".mm", Language::Cpp}, {".cu", Language::Cpp},
    {".cuh", Language::Cpp}, {".metal", Language::Cpp},
    {".py", Language::Python}, {".pyi", Language::Python}, {".pyw", Language::Python},
    {".js", Language::JavaScript}, {".jsx", Language::JavaScript}, {".mjs", Language::JavaScript},
    {".cjs", Language::JavaScript}, {".ts", Language::JavaScript}, {".tsx", Language::JavaScript},
    {".mts", Language::JavaScript}, {".cts", Language::JavaScript},
    {".json", Language::Json},
    {".sh", Language::Hash}, {".bash", Language::Hash}, {".zsh", Language::Hash}, {".fish", Language::Hash},
    {".rb", Language::Hash}, {".rake", Language::Hash}, {".gemspec", Language::Hash}, {".pl", Language::Hash},
    {".yaml", Language::Hash}, {".yml", Language::Hash}, {".toml", Language::Hash}, {".cmake", Language::Hash},
    {".mk", Language::Hash}, {".tf", Language::Hash}, {".r", Language::Hash},
    {"Makefile", Language::Hash}, {"GNUmakefile", Language::Hash}, {"Dockerfile", Language::Hash},
    {"CMakeLists.txt", Language::Hash}, {"Gemfile", Language::Hash}, {"Rakefile", Language::Hash},
    {".gitignore", Language::Hash}, {".gitattributes", Language::Hash},
    {".sql", Language::Sql}, {".lua", Language::Sql},
    {".rs", Language::Slash}, {".go", Language::Slash}, {".java", Language::Slash}, {".kt", Language::Slash},
    {".kts", Language::Slash}, {".swift", Language::Slash}, {".cs", Language::Slash}, {".scala", Language::Slash},
    {".dart", Language::Slash}, {".groovy", Language::Slash}, {".gradle", Language::Slash},
    {".proto", Language::Slash}, {".zig", Language::Slash}, {".php", Language::Slash},
};

inline Language language(std::string_view path) {
  const size_t slash = path.find_last_of('/');
  const std::string_view name =
      slash == std::string_view::npos ? path : path.substr(slash + 1);
  const size_t dot = name.find_last_of('.');
  std::string ext(dot == std::string_view::npos ? std::string_view{}
                                                : name.substr(dot));
  for (char &c : ext)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  for (const LanguageRule &rule : LANGUAGE_RULES)
    if (rule.match == name || rule.match == ext)
      return rule.language;
  return Language::Plain;
}

// A fence tag, in any case. An unknown tag is Plain, which is an honest "I
// don't know this one" rather than another language's keywords over it.
inline Language language_from_tag(std::string_view tag) {
  std::string lower(tag);
  for (char &c : lower)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (lower == "py" || lower == "python")
    return Language::Python;
  if (lower == "sh" || lower == "bash" || lower == "zsh" ||
      lower == "shell" || lower == "console" || lower == "yaml" ||
      lower == "yml" || lower == "toml" || lower == "rb" || lower == "ruby")
    return Language::Hash;
  if (lower == "sql" || lower == "lua")
    return Language::Sql;
  if (lower == "json")
    return Language::Json;
  if (lower == "c" || lower == "objc")
    return Language::C;
  if (lower == "cpp" || lower == "c++" || lower == "cc" || lower == "h" ||
      lower == "hpp" || lower == "cxx")
    return Language::Cpp;
  if (lower == "js" || lower == "jsx" || lower == "ts" || lower == "tsx" ||
      lower == "javascript" || lower == "typescript")
    return Language::JavaScript;
  if (lower == "java" || lower == "go" || lower == "rust" || lower == "rs" ||
      lower == "kt" || lower == "kotlin" || lower == "swift" ||
      lower == "cs" || lower == "zig" || lower == "proto")
    return Language::Slash;
  return Language::Plain;
}

// What a line inherits from the line above it. Copyable and comparable, so a
// caller can cache one per line and re-lex only from the first line whose
// incoming state changed.
struct State {
  Mode mode = Mode::Code;
  unsigned char skip = 0;
  bool closing = false;
  bool escaped = false;
  unsigned char delimiter_size = 0;
  std::array<char, 16> delimiter{};
  bool operator==(const State &) const = default;

  [[nodiscard]] std::string key() const {
    std::string value{static_cast<char>(mode), static_cast<char>(skip),
                      static_cast<char>(closing), static_cast<char>(escaped),
                      static_cast<char>(delimiter_size)};
    value.append(delimiter.data(), delimiter_size);
    return value;
  }
};

inline Region region(Mode mode) {
  return mode == Mode::Code ? Region::Code
         : mode == Mode::LineComment || mode == Mode::BlockComment
             ? Region::Comment
             : Region::String;
}

inline Region advance_with_lookahead(State &state, Language lang,
                                     std::string_view next) {
  if (next.empty() || lang == Language::Plain)
    return Region::Code;
  const char ch = next.front();
  const Region current = region(state.mode);
  if (state.skip) {
    --state.skip;
    if (!state.skip && state.closing)
      state = {};
    return current;
  }
  auto close = [&](size_t length) {
    state.skip = static_cast<unsigned char>(length - 1);
    state.closing = true;
    if (!state.skip)
      state = {};
    return current;
  };
  if (state.mode == Mode::LineComment) {
    const bool splice =
        (lang == Language::C || lang == Language::Cpp) && state.escaped;
    if (ch == '\n') {
      if (!splice)
        state = {};
      else
        state.escaped = false;
    } else if (ch != '\r')
      state.escaped = ch == '\\';
    return Region::Comment;
  }
  if (state.mode == Mode::BlockComment)
    return next.starts_with("*/") ? close(2) : Region::Comment;
  if (state.mode == Mode::Raw) {
    if (ch == ')' &&
        next.size() >= static_cast<size_t>(state.delimiter_size) + 2 &&
        next.substr(1, state.delimiter_size) ==
            std::string_view(state.delimiter.data(), state.delimiter_size) &&
        next[state.delimiter_size + 1] == '"')
      return close(state.delimiter_size + 2);
    return Region::String;
  }
  if (state.mode != Mode::Code) {
    if (ch == '\r' && next.size() > 1 && next[1] == '\n')
      return Region::String;
    if (state.escaped) {
      state.escaped = false;
      return Region::String;
    }
    if (ch == '\\') {
      state.escaped = true;
      return Region::String;
    }
    if (state.mode == Mode::TripleSingle && next.starts_with("'''"))
      return close(3);
    if (state.mode == Mode::TripleDouble && next.starts_with("\"\"\""))
      return close(3);
    if ((state.mode == Mode::Single && ch == '\'') ||
        (state.mode == Mode::Double && ch == '"') ||
        (state.mode == Mode::Template && ch == '`'))
      return close(1);
    if (ch == '\n' && (state.mode == Mode::Single || state.mode == Mode::Double))
      state = {};
    return Region::String;
  }
  const bool slash = lang == Language::C || lang == Language::Cpp ||
                     lang == Language::JavaScript || lang == Language::Slash;
  if ((slash && next.starts_with("//")) ||
      ((lang == Language::Python || lang == Language::Hash) && ch == '#') ||
      (lang == Language::Sql && next.starts_with("--"))) {
    state.mode = Mode::LineComment;
    state.skip = ch == '#' ? 0 : 1;
    return Region::Comment;
  }
  if (slash && next.starts_with("/*")) {
    state.mode = Mode::BlockComment;
    state.skip = 1;
    return Region::Comment;
  }
  if (lang == Language::Cpp && next.starts_with("R\"")) {
    const size_t end = next.find('(', 2);
    if (end != std::string_view::npos && end - 2 <= state.delimiter.size()) {
      const std::string_view delimiter = next.substr(2, end - 2);
      bool valid = true;
      for (unsigned char value : delimiter)
        valid &= value > 32 && value < 127 && value != '(' && value != ')' &&
                 value != '\\';
      if (valid) {
        state.mode = Mode::Raw;
        state.skip = static_cast<unsigned char>(end);
        state.delimiter_size = static_cast<unsigned char>(delimiter.size());
        for (size_t i = 0; i < delimiter.size(); ++i)
          state.delimiter[i] = delimiter[i];
        return Region::String;
      }
    }
  }
  if (lang == Language::Python &&
      (next.starts_with("'''") || next.starts_with("\"\"\""))) {
    state.mode = ch == '\'' ? Mode::TripleSingle : Mode::TripleDouble;
    state.skip = 2;
    return Region::String;
  }
  if (ch == '\'' || ch == '"' || (lang == Language::JavaScript && ch == '`')) {
    state.mode =
        ch == '\'' ? Mode::Single : ch == '"' ? Mode::Double : Mode::Template;
    return Region::String;
  }
  return Region::Code;
}

inline State scan(std::string_view text, Language lang, State state = {}) {
  for (size_t i = 0; i < text.size(); ++i)
    advance_with_lookahead(state, lang, text.substr(i, LOOKAHEAD_SIZE));
  return state;
}

inline State scan_line(std::string_view text, bool newline, Language lang,
                       State state = {}) {
  for (size_t i = 0; i < text.size(); ++i) {
    const std::string_view next =
        newline && i + 1 == text.size() && text[i] == '\r'
            ? std::string_view("\r\n")
            : text.substr(i, LOOKAHEAD_SIZE);
    advance_with_lookahead(state, lang, next);
  }
  if (newline)
    advance_with_lookahead(state, lang, "\n");
  return state;
}

enum class TokenKind { Plain, Keyword, String, Number, Comment };

struct Token {
  std::string text;
  TokenKind kind = TokenKind::Plain;
};

// Tokens always concatenate back to the input exactly, so a renderer can lay
// them out without a second copy of the source to check against.
inline std::vector<Token> tokenize(std::string_view text, Language lang,
                                   State &state) {
  if (text.empty())
    return {};
  if (lang == Language::Plain)
    return {{std::string(text), TokenKind::Plain}};
  static const std::unordered_set<std::string_view> KEYWORDS = {
      "alignas", "auto", "bool", "break", "case", "catch", "char", "class",
      "const", "constexpr", "continue", "default", "delete", "do", "double",
      "else", "enum", "explicit", "false", "float", "for", "if", "inline",
      "int", "long", "namespace", "new", "nullptr", "private", "protected",
      "public", "return", "short", "signed", "sizeof", "static", "struct",
      "switch", "template", "this", "throw", "true", "try", "typedef",
      "typename", "union", "unsigned", "using", "virtual", "void", "volatile",
      "while", "async", "await", "def", "elif", "except", "finally", "from",
      "import", "in", "is", "lambda", "None", "not", "or", "and", "pass",
      "raise", "self", "with", "yield", "False", "True", "export", "function",
      "let", "var", "null", "undefined", "interface", "type", "fn", "impl",
      "match", "mut", "pub", "trait", "use", "package", "func", "defer", "go",
      "range", "select", "chan", "map", "val", "fun", "override", "SELECT",
      "FROM", "WHERE", "JOIN"};
  std::vector<Token> out;
  auto emit = [&](std::string_view value, TokenKind kind) {
    if (value.empty())
      return;
    if (!out.empty() && out.back().kind == kind)
      out.back().text.append(value);
    else
      out.push_back({std::string(value), kind});
  };
  auto flush = [&](std::string_view value, Region where) {
    if (where != Region::Code) {
      emit(value, where == Region::Comment ? TokenKind::Comment
                                           : TokenKind::String);
      return;
    }
    for (size_t i = 0; i < value.size();) {
      const size_t start = i;
      const auto ch = static_cast<unsigned char>(value[i]);
      TokenKind kind = TokenKind::Plain;
      if (std::isdigit(ch)) {
        ++i;
        while (i < value.size() &&
               (std::isalnum(static_cast<unsigned char>(value[i])) ||
                value[i] == '.'))
          ++i;
        kind = TokenKind::Number;
      } else if (std::isalpha(ch) || ch == '_') {
        ++i;
        while (i < value.size() &&
               (std::isalnum(static_cast<unsigned char>(value[i])) ||
                value[i] == '_'))
          ++i;
        if (KEYWORDS.contains(value.substr(start, i - start)))
          kind = TokenKind::Keyword;
      } else
        ++i;
      emit(value.substr(start, i - start), kind);
    }
  };
  size_t start = 0;
  Region previous = region(state.mode);
  for (size_t i = 0; i < text.size(); ++i) {
    const Region here = advance_with_lookahead(
        state, lang, text.substr(i, LOOKAHEAD_SIZE));
    if (i && here != previous) {
      flush(text.substr(start, i - start), previous);
      start = i;
    }
    previous = here;
  }
  flush(text.substr(start), previous);
  return out;
}

// One line without its newline, carrying `state` into the next. The newline
// still has to reach the scanner, or a line comment would never end.
inline std::vector<Token> tokenize_line(std::string_view text, Language lang,
                                        State &state, bool newline = true) {
  std::vector<Token> tokens = tokenize(text, lang, state);
  if (newline)
    advance_with_lookahead(state, lang, "\n");
  return tokens;
}

inline std::vector<Token> tokenize(std::string_view text,
                                   std::string_view path) {
  State state;
  return tokenize(text, language(path), state);
}

} // namespace afterhours::code_lexer

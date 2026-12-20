#pragma once

// afterhours JSON plugin: a small C++ value type over vendored yyjson.
//
// Json is a shared mutable document handle, closer to a DOM node reference
// than to nlohmann::json's deep-copy value. Copies keep the backing yyjson
// document alive and refer to the same node; assignment rewrites the node in
// place, which is what makes `root["key"] = value` work. Use clone() when an
// independent document is needed. Because handles refer to mutable nodes,
// const does not deep-freeze a document: a mutable child obtained through a
// const parent can still be assigned through. yyjson also preserves duplicate
// object keys; lookups and assignment use the first matching key, unlike
// nlohmann's map-backed last-wins model. A moved-from Json becomes null.
//
// Targets that use this header must also compile vendor/yyjson/yyjson.c as C.

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#ifndef AFTER_HOURS_LITE_RUNTIME
#include <istream>
#include <ostream>
#include <sstream>
#endif
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <type_traits>
#include <utility>
#include <vector>

#include "../../vendor/yyjson/yyjson.h"
#include "../exception_policy.h"

namespace afterhours {

struct JsonError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct JsonParseOptions {
  bool allow_comments = false;
  bool allow_trailing_commas = false;
  bool allow_inf_nan = false;
};

struct JsonParseResult;

class Json {
  struct Doc {
    yyjson_mut_doc *doc = nullptr;
    // Document-level because handles are: every copy and child of a
    // document sees the same last error.
    std::string error;
    ~Doc() {
      if (doc) yyjson_mut_doc_free(doc);
    }
    Doc() = default;
    Doc(const Doc &) = delete;
    Doc &operator=(const Doc &) = delete;
  };

  using DocPtr = std::shared_ptr<Doc>;
  enum struct Force { Auto, Array, Object };

  DocPtr doc_;
  yyjson_mut_val *val_ = nullptr;

  static DocPtr make_doc() {
    auto doc = std::make_shared<Doc>();
    doc->doc = yyjson_mut_doc_new(nullptr);
    if (!doc->doc) throw_or_fatal(std::bad_alloc());
    return doc;
  }

  static DocPtr wrap_doc(yyjson_mut_doc *raw) {
    auto doc = std::make_shared<Doc>();
    doc->doc = raw;
    return doc;
  }

  Json(DocPtr doc, yyjson_mut_val *val) : doc_(std::move(doc)), val_(val) {}

  yyjson_mut_doc *raw_doc() const { return doc_ ? doc_->doc : nullptr; }

  static yyjson_mut_val *checked(yyjson_mut_val *value) {
    if (!value) throw_or_fatal(std::bad_alloc());
    return value;
  }

  static yyjson_mut_val *copy_into(yyjson_mut_doc *target, const Json &src) {
    if (!src.val_) return checked(yyjson_mut_null(target));
    return checked(yyjson_mut_val_mut_copy(target, src.val_));
  }

  void assign_from(const Json &other) {
    if (doc_ == other.doc_ && val_ == other.val_) return;
    if (!val_) {
      doc_ = make_doc();
      init_root(copy_into(raw_doc(), other));
      return;
    }
    yyjson_mut_val *copy = copy_into(raw_doc(), other);
    yyjson_mut_val *next = val_->next;
    val_->tag = copy->tag;
    val_->uni = copy->uni;
    val_->next = next;
  }

  void init_root(yyjson_mut_val *value) {
    val_ = checked(value);
    yyjson_mut_doc_set_root(raw_doc(), val_);
  }

  static bool is_object_pair(const Json &value) {
    if (!value.is_array() || value.size() != 2) return false;
    yyjson_mut_val *first = yyjson_mut_arr_get(value.val_, 0);
    return first && yyjson_mut_is_str(first);
  }

  Json(std::initializer_list<Json> init, Force force) : doc_(make_doc()) {
    bool object = force == Force::Object;
    if (force == Force::Auto && init.size() > 0) {
      object = true;
      for (const Json &item : init) {
        if (!is_object_pair(item)) {
          object = false;
          break;
        }
      }
    }

    if (object) {
      init_root(yyjson_mut_obj(raw_doc()));
      for (const Json &item : init) {
        Json key = item[static_cast<size_t>(0)];
        Json value = item[static_cast<size_t>(1)];
        std::string key_text = key.get<std::string>();
        yyjson_mut_val *key_val =
            checked(yyjson_mut_strncpy(raw_doc(), key_text.data(),
                                       key_text.size()));
        yyjson_mut_val *value_val = copy_into(raw_doc(), value);
        if (!yyjson_mut_obj_add(val_, key_val, value_val))
          fail(std::bad_alloc());
      }
    } else {
      init_root(yyjson_mut_arr(raw_doc()));
      for (const Json &item : init) {
        if (!yyjson_mut_arr_append(val_, copy_into(raw_doc(), item)))
          fail(std::bad_alloc());
      }
    }
  }

  template <typename E> [[noreturn]] void fail(const E &error) const {
    if (doc_) doc_->error = error.what();
    throw_or_fatal(error);
  }

  // A type error has no sentinel to return: get<int>() on a string and
  // at() on a missing key are programmer errors, so they throw normally
  // and abort without exceptions. Check is_*()/contains() first, or read
  // untrusted documents through parse_result() and a settings table.
  [[noreturn]] void type_error(const char *wanted) const {
    fail(JsonError(std::string("JSON type error: expected ") + wanted +
                   ", got " + type_name()));
  }

  static Json failed_parse(std::string message) {
    Json result;
    result.doc_->error = std::move(message);
    return result;
  }

  template <typename T> struct is_vector : std::false_type {};
  template <typename T, typename A>
  struct is_vector<std::vector<T, A>> : std::true_type {};

  template <typename T> struct is_string_map : std::false_type {};
  template <typename V, typename C, typename A>
  struct is_string_map<std::map<std::string, V, C, A>> : std::true_type {};
  template <typename V, typename H, typename E, typename A>
  struct is_string_map<std::unordered_map<std::string, V, H, E, A>>
      : std::true_type {};

public:
  using value_type = Json;
  using object_t = std::map<std::string, Json>;
  using array_t = std::vector<Json>;
  using string_t = std::string;
  using boolean_t = bool;
  using number_integer_t = int64_t;
  using number_unsigned_t = uint64_t;
  using number_float_t = double;

  enum class value_t {
    null,
    object,
    array,
    string,
    boolean,
    number_integer,
    number_unsigned,
    number_float,
    binary,
    discarded,
  };

  Json() : doc_(make_doc()) { init_root(yyjson_mut_null(raw_doc())); }
  Json(std::nullptr_t) : Json() {}

  Json(bool value) : doc_(make_doc()) {
    init_root(yyjson_mut_bool(raw_doc(), value));
  }

  template <typename T>
    requires(std::is_integral_v<T> && !std::is_same_v<std::decay_t<T>, bool>)
  Json(T value) : doc_(make_doc()) {
    if constexpr (std::is_signed_v<T>) {
      init_root(yyjson_mut_int(raw_doc(), static_cast<int64_t>(value)));
    } else {
      init_root(yyjson_mut_uint(raw_doc(), static_cast<uint64_t>(value)));
    }
  }

  template <typename T>
    requires(std::is_floating_point_v<T>)
  Json(T value) : doc_(make_doc()) {
    init_root(yyjson_mut_real(raw_doc(), static_cast<double>(value)));
  }

  template <typename T>
    requires(std::is_enum_v<T>)
  Json(T value) : Json(static_cast<std::underlying_type_t<T>>(value)) {}

  Json(const char *value) : doc_(make_doc()) {
    if (!value) {
      init_root(yyjson_mut_null(raw_doc()));
    } else {
      init_root(yyjson_mut_strncpy(raw_doc(), value, std::string_view(value).size()));
    }
  }

  Json(std::string_view value) : doc_(make_doc()) {
    init_root(yyjson_mut_strncpy(raw_doc(), value.data(), value.size()));
  }

  Json(const std::string &value) : Json(std::string_view(value)) {}

  template <typename T>
    requires(is_vector<std::decay_t<T>>::value)
  Json(const T &values) : doc_(make_doc()) {
    init_root(yyjson_mut_arr(raw_doc()));
    for (const auto &value : values) push_back(Json(value));
  }

  template <typename T>
    requires(is_string_map<std::decay_t<T>>::value)
  Json(const T &values) : doc_(make_doc()) {
    init_root(yyjson_mut_obj(raw_doc()));
    for (const auto &[key, value] : values) (*this)[key] = Json(value);
  }

  Json(std::initializer_list<Json> init) : Json(init, Force::Auto) {}

  Json(const Json &) = default;

  Json(Json &&other) noexcept
      : doc_(std::move(other.doc_)), val_(other.val_) {
    other.val_ = nullptr;
  }

  Json &operator=(const Json &other) {
    assign_from(other);
    return *this;
  }

  Json &operator=(Json &&other) {
    if (this == &other) return *this;
    if (!val_) {
      doc_ = std::move(other.doc_);
      val_ = other.val_;
      other.val_ = nullptr;
      return *this;
    }
    assign_from(other);
    other.doc_.reset();
    other.val_ = nullptr;
    return *this;
  }

  Json &operator=(std::initializer_list<Json> init) {
    assign_from(Json(init));
    return *this;
  }

  static Json object() {
    Json result;
    yyjson_mut_set_obj(result.val_);
    return result;
  }

  static Json object(std::initializer_list<Json> init) {
    return Json(init, Force::Object);
  }

  static Json array() {
    Json result;
    yyjson_mut_set_arr(result.val_);
    return result;
  }

  static Json array(std::initializer_list<Json> init) {
    return Json(init, Force::Array);
  }

  // The recoverable parse: on failure value is the same null Json the
  // allow_exceptions=false spelling always returned, error says why, and
  // position is where yyjson stopped. Allocation failure is not dressed
  // up as a parse error; it throws normally and aborts without exceptions.
  static JsonParseResult parse_result(std::string_view text,
                                      JsonParseOptions options = {});

  // The last parse, write, or access error recorded on this document, or
  // empty. A successful dump() clears it.
  std::string_view error() const {
    return doc_ ? std::string_view(doc_->error) : std::string_view{};
  }

  bool has_error() const { return !error().empty(); }

  static Json parse(std::string_view text, JsonParseOptions options) {
    return parse_impl(text, options, true);
  }

  static Json parse(std::string_view text) {
    return parse_impl(text, JsonParseOptions{}, true);
  }

  // Compatibility with the small part of nlohmann's parse signature that the
  // settings preserve path used: parse(text, nullptr, allow_exceptions,
  // ignore_comments).
  static Json parse(std::string_view text, std::nullptr_t,
                    bool allow_exceptions = true,
                    bool ignore_comments = false) {
    JsonParseOptions options;
    options.allow_comments = ignore_comments;
    return parse_impl(text, options, allow_exceptions);
  }

#ifndef AFTER_HOURS_LITE_RUNTIME
  // The stream spellings. A lite unit has the text already, from
  // files::read_string or read_whole_file, and parses that.
  static Json parse(std::istream &input, JsonParseOptions options) {
    std::stringstream buffer;
    buffer << input.rdbuf();
    return parse_impl(buffer.str(), options, true);
  }

  static Json parse(std::istream &input) {
    return parse(input, JsonParseOptions{});
  }

  static Json parse(std::istream &input, std::nullptr_t,
                    bool allow_exceptions = true,
                    bool ignore_comments = false) {
    JsonParseOptions options;
    options.allow_comments = ignore_comments;
    std::stringstream buffer;
    buffer << input.rdbuf();
    return parse_impl(buffer.str(), options, allow_exceptions);
  }
#endif

  static Json parse(const char *first, const char *last, std::nullptr_t,
                    bool allow_exceptions = true,
                    bool ignore_comments = false) {
    JsonParseOptions options;
    options.allow_comments = ignore_comments;
    if (!first || last < first) {
      if (!allow_exceptions)
        return failed_parse("JSON parse error: invalid input range");
      throw_or_fatal(JsonError("JSON parse error: invalid input range"));
    }
    return parse_impl(
        std::string_view(first, static_cast<size_t>(last - first)), options,
        allow_exceptions);
  }

  Json clone() const {
    auto doc = make_doc();
    yyjson_mut_val *copy = copy_into(doc->doc, *this);
    yyjson_mut_doc_set_root(doc->doc, copy);
    return Json(std::move(doc), copy);
  }

  std::string dump(int indent = -1, char indent_char = ' ',
                   bool ensure_ascii = false) const {
    if (auto text = try_dump(indent, indent_char, ensure_ascii))
      return *text;
    throw_or_fatal(JsonError(std::string(error())));
  }

  // dump() without the throw: yyjson refuses values JSON cannot spell,
  // such as an infinity a game computed, and a settings save should
  // report that rather than die on it. error() carries the reason.
  std::optional<std::string> try_dump(int indent = -1,
                                      char indent_char = ' ',
                                      bool ensure_ascii = false) const {
    auto tmp = make_doc();
    yyjson_mut_val *copy = copy_into(tmp->doc, *this);
    yyjson_mut_doc_set_root(tmp->doc, copy);

    yyjson_write_flag flags = 0;
    if (indent >= 0) {
      if (indent == 2 && indent_char == ' ')
        flags |= YYJSON_WRITE_PRETTY_TWO_SPACES;
      else
        flags |= YYJSON_WRITE_PRETTY;
    }
    if (ensure_ascii) flags |= YYJSON_WRITE_ESCAPE_UNICODE;

    size_t length = 0;
    yyjson_write_err error{};
    char *text = yyjson_mut_write_opts(tmp->doc, flags, nullptr, &length,
                                       &error);
    if (!text) {
      if (doc_)
        doc_->error = std::string("JSON write error: ") +
                      (error.msg ? error.msg : "unknown error");
      return std::nullopt;
    }
    if (doc_) doc_->error.clear();
    std::string result(text, length);
    std::free(text);

    if (indent < 0) return result;
    const bool native_two =
        indent == 2 && indent_char == ' ';
    const bool native_four = indent == 4 && indent_char == ' ';
    if (native_two || native_four) return result;

    auto reindent = [indent, indent_char](const std::string &input) {
      std::string output;
      output.reserve(input.size());
      bool in_string = false;
      bool escaped = false;
      bool line_start = true;
      size_t old_indent = 0;
      for (char c : input) {
        if (line_start) {
          if (c == ' ') {
            ++old_indent;
            continue;
          }
          if (c == '\n') {
            output.push_back(c);
            old_indent = 0;
            continue;
          }
          if (old_indent > 0) {
            const size_t depth = old_indent / 4;
            if (indent_char == '\t') {
              output.append(depth * static_cast<size_t>(indent), '\t');
            } else {
              output.append(depth * static_cast<size_t>(indent), indent_char);
            }
          }
          line_start = false;
          old_indent = 0;
        }
        output.push_back(c);
        if (in_string) {
          if (escaped) escaped = false;
          else if (c == '\\') escaped = true;
          else if (c == '"') in_string = false;
        } else if (c == '"') {
          in_string = true;
        } else if (c == '\n') {
          line_start = true;
        }
      }
      return output;
    };
    return reindent(result);
  }

  bool is_null() const { return !val_ || yyjson_mut_is_null(val_); }
  bool is_boolean() const { return val_ && yyjson_mut_is_bool(val_); }
  bool is_number() const { return val_ && yyjson_mut_is_num(val_); }
  bool is_number_integer() const {
    return val_ && (yyjson_mut_is_sint(val_) || yyjson_mut_is_uint(val_));
  }
  bool is_number_unsigned() const { return val_ && yyjson_mut_is_uint(val_); }
  bool is_number_float() const { return val_ && yyjson_mut_is_real(val_); }
  bool is_string() const { return val_ && yyjson_mut_is_str(val_); }
  bool is_array() const { return val_ && yyjson_mut_is_arr(val_); }
  bool is_object() const { return val_ && yyjson_mut_is_obj(val_); }
  bool is_primitive() const {
    return is_null() || is_boolean() || is_number() || is_string();
  }
  bool is_structured() const { return is_array() || is_object(); }

  value_t type() const {
    if (is_object()) return value_t::object;
    if (is_array()) return value_t::array;
    if (is_string()) return value_t::string;
    if (is_boolean()) return value_t::boolean;
    if (is_number_float()) return value_t::number_float;
    if (is_number_unsigned()) return value_t::number_unsigned;
    if (is_number_integer()) return value_t::number_integer;
    if (is_null()) return value_t::null;
    return value_t::discarded;
  }

  std::string type_name() const {
    if (is_null()) return "null";
    if (is_boolean()) return "boolean";
    if (is_number()) return "number";
    if (is_string()) return "string";
    if (is_array()) return "array";
    if (is_object()) return "object";
    return "discarded";
  }

  size_t size() const {
    if (is_array() || is_object()) return yyjson_mut_get_len(val_);
    return is_null() ? 0 : 1;
  }

  bool empty() const {
    if (is_null()) return true;
    if (is_string()) return yyjson_mut_get_len(val_) == 0;
    if (is_structured()) return size() == 0;
    return false;
  }

  bool contains(std::string_view key) const {
    return is_object() &&
           yyjson_mut_obj_getn(val_, key.data(), key.size()) != nullptr;
  }

  bool contains(size_t index) const { return is_array() && index < size(); }

  Json at(std::string_view key) const {
    if (!is_object()) type_error("object");
    yyjson_mut_val *found = yyjson_mut_obj_getn(val_, key.data(), key.size());
    if (!found) fail(std::out_of_range("JSON object key not found"));
    return Json(doc_, found);
  }

  Json at(size_t index) const {
    if (!is_array()) type_error("array");
    yyjson_mut_val *found = yyjson_mut_arr_get(val_, index);
    if (!found) fail(std::out_of_range("JSON array index out of range"));
    return Json(doc_, found);
  }

  Json operator[](std::string_view key) const {
    if (!is_object()) return Json();
    yyjson_mut_val *found = yyjson_mut_obj_getn(val_, key.data(), key.size());
    return found ? Json(doc_, found) : Json();
  }

  Json operator[](std::string_view key) {
    if (!val_) {
      doc_ = make_doc();
      init_root(yyjson_mut_obj(raw_doc()));
    }
    if (is_null()) yyjson_mut_set_obj(val_);
    if (!is_object()) type_error("object");
    yyjson_mut_val *found = yyjson_mut_obj_getn(val_, key.data(), key.size());
    if (found) return Json(doc_, found);

    yyjson_mut_val *child = checked(yyjson_mut_null(raw_doc()));
    yyjson_mut_val *key_val =
        checked(yyjson_mut_strncpy(raw_doc(), key.data(), key.size()));
    if (!yyjson_mut_obj_add(val_, key_val, child)) fail(std::bad_alloc());
    return Json(doc_, child);
  }

  Json operator[](const char *key) const {
    return (*this)[std::string_view(key ? key : "")];
  }

  Json operator[](const char *key) {
    return (*this)[std::string_view(key ? key : "")];
  }

  Json operator[](size_t index) const {
    if (!is_array()) return Json();
    yyjson_mut_val *found = yyjson_mut_arr_get(val_, index);
    return found ? Json(doc_, found) : Json();
  }

  Json operator[](size_t index) {
    if (!val_) {
      doc_ = make_doc();
      init_root(yyjson_mut_arr(raw_doc()));
    }
    if (is_null()) yyjson_mut_set_arr(val_);
    if (!is_array()) type_error("array");
    while (size() <= index) push_back(Json());
    yyjson_mut_val *found = yyjson_mut_arr_get(val_, index);
    return Json(doc_, found);
  }

  Json operator[](int index) const {
    return index < 0 ? Json() : (*this)[static_cast<size_t>(index)];
  }

  Json operator[](int index) {
    if (index < 0) fail(std::out_of_range("JSON array index out of range"));
    return (*this)[static_cast<size_t>(index)];
  }

  void push_back(const Json &value) {
    if (!val_) {
      doc_ = make_doc();
      init_root(yyjson_mut_arr(raw_doc()));
    }
    if (is_null()) yyjson_mut_set_arr(val_);
    if (!is_array()) type_error("array");
    if (!yyjson_mut_arr_append(val_, copy_into(raw_doc(), value)))
      fail(std::bad_alloc());
  }

  void update(const Json &other) {
    if (!other.is_object()) other.type_error("object");
    if (!val_) {
      doc_ = make_doc();
      init_root(yyjson_mut_obj(raw_doc()));
    }
    if (is_null()) yyjson_mut_set_obj(val_);
    if (!is_object()) type_error("object");
    for (auto &[key, value] : other.items()) (*this)[key] = value;
  }

  std::vector<std::pair<std::string, Json>> items() const {
    std::vector<std::pair<std::string, Json>> result;
    if (is_array()) {
      result.reserve(size());
      size_t index = 0;
      for (const Json &value : array_values())
        result.emplace_back(std::to_string(index++), value);
      return result;
    }
    if (!is_object()) return result;
    result.reserve(size());
    yyjson_mut_obj_iter iter = yyjson_mut_obj_iter_with(val_);
    yyjson_mut_val *key = nullptr;
    while ((key = yyjson_mut_obj_iter_next(&iter)) != nullptr) {
      yyjson_mut_val *value = yyjson_mut_obj_iter_get_val(key);
      result.emplace_back(
          std::string(yyjson_mut_get_str(key), yyjson_mut_get_len(key)),
          Json(doc_, value));
    }
    return result;
  }

  std::vector<Json> array_values() const {
    std::vector<Json> result;
    if (!is_array()) return result;
    result.reserve(size());
    yyjson_mut_arr_iter iter = yyjson_mut_arr_iter_with(val_);
    yyjson_mut_val *value = nullptr;
    while ((value = yyjson_mut_arr_iter_next(&iter)) != nullptr)
      result.push_back(Json(doc_, value));
    return result;
  }

  class iterator {
    friend class Json;

    DocPtr doc_;
    yyjson_mut_arr_iter arr_iter_{};
    yyjson_mut_obj_iter obj_iter_{};
    yyjson_mut_val *current_ = nullptr;
    bool object_ = false;

    void advance() {
      current_ = object_ ? yyjson_mut_obj_iter_next(&obj_iter_)
                          : yyjson_mut_arr_iter_next(&arr_iter_);
    }

  public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = Json;
    using difference_type = std::ptrdiff_t;
    using pointer = void;
    using reference = Json;

    iterator() = default;

    iterator(DocPtr doc, yyjson_mut_val *container) : doc_(std::move(doc)) {
      if (!container) return;
      if (yyjson_mut_is_arr(container)) {
        arr_iter_ = yyjson_mut_arr_iter_with(container);
        advance();
      } else if (yyjson_mut_is_obj(container)) {
        object_ = true;
        obj_iter_ = yyjson_mut_obj_iter_with(container);
        advance();
      }
    }

    Json operator*() const {
      yyjson_mut_val *value =
          object_ ? yyjson_mut_obj_iter_get_val(current_) : current_;
      return Json(doc_, value);
    }

    Json value() const { return **this; }

    std::string key() const {
      if (!object_ || !current_) return {};
      return std::string(yyjson_mut_get_str(current_),
                         yyjson_mut_get_len(current_));
    }

    iterator &operator++() {
      if (current_) advance();
      return *this;
    }

    iterator operator++(int) {
      iterator old = *this;
      ++(*this);
      return old;
    }

    friend bool operator==(const iterator &a, const iterator &b) {
      return a.current_ == b.current_;
    }

    friend bool operator!=(const iterator &a, const iterator &b) {
      return !(a == b);
    }
  };

  using const_iterator = iterator;

  iterator begin() { return is_structured() ? iterator(doc_, val_) : iterator(); }
  iterator begin() const {
    return is_structured() ? iterator(doc_, val_) : iterator();
  }
  iterator end() { return iterator(); }
  iterator end() const { return iterator(); }

  iterator find(std::string_view key) {
    if (!is_object()) return end();
    for (auto it = begin(); it != end(); ++it) {
      if (it.key() == key) return it;
    }
    return end();
  }

  iterator find(std::string_view key) const {
    if (!is_object()) return end();
    for (auto it = begin(); it != end(); ++it) {
      if (it.key() == key) return it;
    }
    return end();
  }

  iterator find(const char *key) {
    return find(std::string_view(key ? key : ""));
  }

  iterator find(const char *key) const {
    return find(std::string_view(key ? key : ""));
  }

  iterator erase(iterator pos) {
    if (!pos.current_) return end();
    if (pos.object_) {
      if (!is_object() || pos.obj_iter_.obj != val_)
        fail(std::out_of_range("JSON object iterator out of range"));
      yyjson_mut_obj_iter_remove(&pos.obj_iter_);
    } else {
      if (!is_array() || pos.arr_iter_.arr != val_)
        fail(std::out_of_range("JSON array iterator out of range"));
      yyjson_mut_arr_iter_remove(&pos.arr_iter_);
    }
    pos.advance();
    return pos;
  }

  template <typename T> T get() const {
    using U = std::decay_t<T>;
    if constexpr (std::is_same_v<U, Json>) {
      return *this;
    } else if constexpr (std::is_same_v<U, bool>) {
      if (!is_boolean()) type_error("boolean");
      return yyjson_mut_get_bool(val_);
    } else if constexpr (std::is_same_v<U, std::string>) {
      if (!is_string()) type_error("string");
      return std::string(yyjson_mut_get_str(val_), yyjson_mut_get_len(val_));
    } else if constexpr (std::is_same_v<U, std::string_view>) {
      if (!is_string()) type_error("string");
      return std::string_view(yyjson_mut_get_str(val_),
                              yyjson_mut_get_len(val_));
    } else if constexpr (std::is_same_v<U, const char *>) {
      if (!is_string()) type_error("string");
      return yyjson_mut_get_str(val_);
    } else if constexpr (std::is_enum_v<U>) {
      return static_cast<U>(get<std::underlying_type_t<U>>());
    } else if constexpr (std::is_integral_v<U>) {
      if (!is_number()) type_error("number");
      if (yyjson_mut_is_uint(val_))
        return static_cast<U>(yyjson_mut_get_uint(val_));
      if (yyjson_mut_is_sint(val_))
        return static_cast<U>(yyjson_mut_get_sint(val_));
      return static_cast<U>(yyjson_mut_get_real(val_));
    } else if constexpr (std::is_floating_point_v<U>) {
      if (!is_number()) type_error("number");
      return static_cast<U>(yyjson_mut_get_num(val_));
    } else if constexpr (is_string_map<U>::value) {
      if (!is_object()) type_error("object");
      U result;
      for (auto &[key, value] : items())
        result.emplace(key, value.template get<typename U::mapped_type>());
      return result;
    } else if constexpr (is_vector<U>::value) {
      if (!is_array()) type_error("array");
      U result;
      result.reserve(size());
      for (const Json &item : array_values())
        result.push_back(item.get<typename U::value_type>());
      return result;
    } else {
      static_assert(sizeof(U) == 0, "unsupported Json::get<T>() type");
    }
  }

  template <typename T>
  std::decay_t<T> value(std::string_view key, T &&default_value) const {
    using U = std::decay_t<T>;
    if (is_object() && contains(key)) return at(key).template get<U>();
    return U(std::forward<T>(default_value));
  }

  operator std::string() const { return get<std::string>(); }

  template <typename T>
    requires(is_vector<std::decay_t<T>>::value ||
             is_string_map<std::decay_t<T>>::value)
  operator T() const {
    return get<std::decay_t<T>>();
  }

  yyjson_mut_doc *raw_document() const { return raw_doc(); }
  yyjson_mut_val *raw_value() const { return val_; }

  friend bool operator==(const Json &a, const Json &b) {
    if (a.val_ == b.val_) return true;
    if (!a.val_ || !b.val_) return a.is_null() && b.is_null();
    return yyjson_mut_equals(a.val_, b.val_);
  }

  friend bool operator!=(const Json &a, const Json &b) { return !(a == b); }

#ifndef AFTER_HOURS_LITE_RUNTIME
  friend std::ostream &operator<<(std::ostream &out, const Json &value) {
    return out << value.dump();
  }

  friend std::istream &operator>>(std::istream &in, Json &value) {
    std::stringstream buffer;
    buffer << in.rdbuf();
    value = Json::parse(buffer.str());
    return in;
  }
#endif

private:
  static Json parse_impl(std::string_view text, JsonParseOptions options,
                         bool allow_exceptions);
};

struct JsonParseResult {
  Json value;
  std::string error;
  std::size_t position = 0;

  [[nodiscard]] bool ok() const { return error.empty(); }
  explicit operator bool() const { return ok(); }
};

inline JsonParseResult Json::parse_result(std::string_view text,
                                          JsonParseOptions options) {
  yyjson_read_flag flags = 0;
  if (options.allow_comments) flags |= YYJSON_READ_ALLOW_COMMENTS;
  if (options.allow_trailing_commas)
    flags |= YYJSON_READ_ALLOW_TRAILING_COMMAS;
  if (options.allow_inf_nan) flags |= YYJSON_READ_ALLOW_INF_AND_NAN;

  yyjson_read_err read_error{};
  yyjson_doc *parsed =
      yyjson_read_opts(const_cast<char *>(text.data()), text.size(), flags,
                       nullptr, &read_error);
  if (!parsed) {
    std::string message = std::string("JSON parse error at ") +
                          std::to_string(read_error.pos) + ": " +
                          (read_error.msg ? read_error.msg : "unknown error");
    return {failed_parse(message), message, read_error.pos};
  }

  yyjson_mut_doc *mutable_doc = yyjson_doc_mut_copy(parsed, nullptr);
  yyjson_doc_free(parsed);
  if (!mutable_doc) throw_or_fatal(std::bad_alloc());

  auto doc = wrap_doc(mutable_doc);
  yyjson_mut_val *root = yyjson_mut_doc_get_root(mutable_doc);
  if (!root) {
    root = checked(yyjson_mut_null(mutable_doc));
    yyjson_mut_doc_set_root(mutable_doc, root);
  }
  return {Json(std::move(doc), root), {}, 0};
}

inline Json Json::parse_impl(std::string_view text, JsonParseOptions options,
                             bool allow_exceptions) {
  JsonParseResult result = parse_result(text, options);
  if (result.ok() || !allow_exceptions) return result.value;
  throw_or_fatal(JsonError(result.error));
}

} // namespace afterhours

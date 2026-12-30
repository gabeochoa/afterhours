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

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <istream>
#include <limits>
#include <map>
#include <memory>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <type_traits>
#include <utility>
#include <vector>

#include "../../vendor/yyjson/yyjson.h"

namespace afterhours {

struct JsonError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct JsonParseOptions {
  bool allow_comments = false;
  bool allow_trailing_commas = false;
  bool allow_inf_nan = false;
};

class Json {
  struct Doc {
    yyjson_mut_doc *doc = nullptr;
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
    if (!doc->doc) throw std::bad_alloc();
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
    if (!value) throw std::bad_alloc();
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

  // A default string_view has null data; yyjson rejects that as bad_alloc.
  static const char *view_data(std::string_view text) {
    return text.data() ? text.data() : "";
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
          throw std::bad_alloc();
      }
    } else {
      init_root(yyjson_mut_arr(raw_doc()));
      for (const Json &item : init) {
        if (!yyjson_mut_arr_append(val_, copy_into(raw_doc(), item)))
          throw std::bad_alloc();
      }
    }
  }

  [[noreturn]] void type_error(const char *wanted) const {
    throw JsonError(std::string("JSON type error: expected ") + wanted +
                    ", got " + type_name());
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
    init_root(yyjson_mut_strncpy(raw_doc(), view_data(value), value.size()));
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

  static Json parse(const char *first, const char *last, std::nullptr_t,
                    bool allow_exceptions = true,
                    bool ignore_comments = false) {
    JsonParseOptions options;
    options.allow_comments = ignore_comments;
    if (!first || last < first) {
      if (!allow_exceptions) return Json();
      throw JsonError("JSON parse error: invalid input range");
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
      throw JsonError(std::string("JSON write error: ") +
                      (error.msg ? error.msg : "unknown error"));
    }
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
    if (native_two) {
      auto two_space = dump(2, ' ', ensure_ascii);
      std::string adjusted;
      adjusted.reserve(two_space.size());
      bool in_string = false;
      bool escaped = false;
      bool line_start = true;
      size_t old_indent = 0;
      for (char c : two_space) {
        if (line_start && c == ' ') {
          ++old_indent;
          continue;
        }
        if (line_start && c == '\n') {
          adjusted.push_back(c);
          old_indent = 0;
          continue;
        }
        if (line_start) {
          const size_t depth = old_indent / 2;
          adjusted.append(depth * static_cast<size_t>(indent), indent_char);
          line_start = false;
          old_indent = 0;
        }
        adjusted.push_back(c);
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
      return adjusted;
    }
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
           yyjson_mut_obj_getn(val_, view_data(key), key.size()) != nullptr;
  }

  bool contains(size_t index) const { return is_array() && index < size(); }

  Json at(std::string_view key) const {
    if (!is_object()) type_error("object");
    yyjson_mut_val *found = yyjson_mut_obj_getn(val_, view_data(key), key.size());
    if (!found) throw std::out_of_range("JSON object key not found");
    return Json(doc_, found);
  }

  Json at(size_t index) const {
    if (!is_array()) type_error("array");
    yyjson_mut_val *found = yyjson_mut_arr_get(val_, index);
    if (!found) throw std::out_of_range("JSON array index out of range");
    return Json(doc_, found);
  }

  Json operator[](std::string_view key) const {
    if (!is_object()) return Json();
    yyjson_mut_val *found = yyjson_mut_obj_getn(val_, view_data(key), key.size());
    return found ? Json(doc_, found) : Json();
  }

  Json operator[](std::string_view key) {
    if (!val_) {
      doc_ = make_doc();
      init_root(yyjson_mut_obj(raw_doc()));
    }
    if (is_null()) yyjson_mut_set_obj(val_);
    if (!is_object()) type_error("object");
    yyjson_mut_val *found = yyjson_mut_obj_getn(val_, view_data(key), key.size());
    if (found) return Json(doc_, found);

    yyjson_mut_val *child = checked(yyjson_mut_null(raw_doc()));
    yyjson_mut_val *key_val =
        checked(yyjson_mut_strncpy(raw_doc(), view_data(key), key.size()));
    if (!yyjson_mut_obj_add(val_, key_val, child)) throw std::bad_alloc();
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
    if (index < 0) throw std::out_of_range("JSON array index out of range");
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
      throw std::bad_alloc();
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
        throw std::out_of_range("JSON object iterator out of range");
      yyjson_mut_obj_iter_remove(&pos.obj_iter_);
    } else {
      if (!is_array() || pos.arr_iter_.arr != val_)
        throw std::out_of_range("JSON array iterator out of range");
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
      const auto out_of_range = []() -> U {
        throw JsonError("JSON number is out of range for the requested type");
      };
      if (yyjson_mut_is_uint(val_)) {
        const uint64_t value = yyjson_mut_get_uint(val_);
        if (std::cmp_greater(value, (std::numeric_limits<U>::max)()))
          return out_of_range();
        return static_cast<U>(value);
      }
      if (yyjson_mut_is_sint(val_)) {
        const int64_t value = yyjson_mut_get_sint(val_);
        if (std::cmp_less(value, (std::numeric_limits<U>::min)()) ||
            std::cmp_greater(value, (std::numeric_limits<U>::max)()))
          return out_of_range();
        return static_cast<U>(value);
      }
      const double value = yyjson_mut_get_real(val_);
      const double low = static_cast<double>((std::numeric_limits<U>::min)());
      const double high =
          std::is_signed_v<U>
              ? -low
              : static_cast<double>((std::numeric_limits<U>::max)()) + 1.0;
      // Truncation makes values just inside low - 1 usable, except for
      // 64-bit signed, where no double sits between low - 1 and low.
      const bool below = (std::is_unsigned_v<U> || sizeof(U) < 8)
                             ? value <= low - 1.0
                             : value < low;
      if (!std::isfinite(value) || below || value >= high)
        return out_of_range();
      return static_cast<U>(value);
    } else if constexpr (std::is_floating_point_v<U>) {
      if (!is_number()) type_error("number");
      const double value = yyjson_mut_get_num(val_);
      if (std::isfinite(value) &&
          std::fabs(value) >
              static_cast<double>((std::numeric_limits<U>::max)()))
        throw JsonError("JSON number is out of range for the requested type");
      return static_cast<U>(value);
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

  friend std::ostream &operator<<(std::ostream &out, const Json &value) {
    return out << value.dump();
  }

  friend std::istream &operator>>(std::istream &in, Json &value) {
    std::stringstream buffer;
    buffer << in.rdbuf();
    value = Json::parse(buffer.str());
    return in;
  }

private:
  static Json parse_impl(std::string_view text, JsonParseOptions options,
                         bool allow_exceptions) {
    yyjson_read_flag flags = 0;
    if (options.allow_comments) flags |= YYJSON_READ_ALLOW_COMMENTS;
    if (options.allow_trailing_commas)
      flags |= YYJSON_READ_ALLOW_TRAILING_COMMAS;
    if (options.allow_inf_nan) flags |= YYJSON_READ_ALLOW_INF_AND_NAN;

    yyjson_read_err error{};
    yyjson_doc *parsed =
        yyjson_read_opts(const_cast<char *>(text.data()), text.size(), flags,
                         nullptr, &error);
    if (!parsed) {
      if (!allow_exceptions) return Json();
      throw JsonError(std::string("JSON parse error at ") +
                      std::to_string(error.pos) + ": " +
                      (error.msg ? error.msg : "unknown error"));
    }

    yyjson_mut_doc *mutable_doc = yyjson_doc_mut_copy(parsed, nullptr);
    yyjson_doc_free(parsed);
    if (!mutable_doc) throw std::bad_alloc();

    auto doc = wrap_doc(mutable_doc);
    yyjson_mut_val *root = yyjson_mut_doc_get_root(mutable_doc);
    if (!root) {
      root = checked(yyjson_mut_null(mutable_doc));
      yyjson_mut_doc_set_root(mutable_doc, root);
    }
    return Json(std::move(doc), root);
  }
};

} // namespace afterhours

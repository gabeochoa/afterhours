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
// Targets that use this header must also compile vendor/yyjson/yyjson.c as C,
// or name the files group of the optional library, which holds yyjson.c and
// these bodies together. yyjson itself is not included here: a document and
// a value are opaque pointers, and the iterator holds yyjson's cursor fields
// as pointers and counts. raw_document() and raw_value() still hand those
// pointers back, and a unit that dereferences them includes yyjson.h itself.

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iosfwd>
#include <iterator>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../config.h"

// Forward declared here, with the C linkage yyjson.h gives them, and
// defined there. Only the bodies include it.
extern "C" {
struct yyjson_mut_doc;
struct yyjson_mut_val;
}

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
    ~Doc();
    Doc() = default;
    Doc(const Doc &) = delete;
    Doc &operator=(const Doc &) = delete;
  };

  using DocPtr = std::shared_ptr<Doc>;
  enum struct Force { Auto, Array, Object };

  DocPtr doc_;
  yyjson_mut_val *val_ = nullptr;

  static DocPtr make_doc();

  static DocPtr wrap_doc(yyjson_mut_doc *raw);

  Json(DocPtr doc, yyjson_mut_val *val) : doc_(std::move(doc)), val_(val) {}

  yyjson_mut_doc *raw_doc() const { return doc_ ? doc_->doc : nullptr; }

  static yyjson_mut_val *checked(yyjson_mut_val *value);

  static yyjson_mut_val *copy_into(yyjson_mut_doc *target, const Json &src);

  void assign_from(const Json &other);

  void init_root(yyjson_mut_val *value);

  // The template constructors' and get<T>'s non-template steps, so a
  // unit building or reading a Json names no yyjson function.
  void init_int(int64_t value);
  void init_uint(uint64_t value);
  void init_real(double value);
  void init_array();
  void init_object();
  bool bool_value() const;
  std::string_view string_value() const;
  int64_t sint_value() const;
  uint64_t uint_value() const;
  double real_value() const;
  double number_value() const;

  static bool is_object_pair(const Json &value);

  Json(std::initializer_list<Json> init, Force force);

  [[noreturn]] void type_error(const char *wanted) const;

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


  Json();
  Json(std::nullptr_t) : Json() {}

  Json(bool value);

  template <typename T>
    requires(std::is_integral_v<T> && !std::is_same_v<std::decay_t<T>, bool>)
  Json(T value) : doc_(make_doc()) {
    if constexpr (std::is_signed_v<T>) {
      init_int(static_cast<int64_t>(value));
    } else {
      init_uint(static_cast<uint64_t>(value));
    }
  }

  template <typename T>
    requires(std::is_floating_point_v<T>)
  Json(T value) : doc_(make_doc()) {
    init_real(static_cast<double>(value));
  }

  template <typename T>
    requires(std::is_enum_v<T>)
  Json(T value) : Json(static_cast<std::underlying_type_t<T>>(value)) {}

  Json(const char *value);

  Json(std::string_view value);

  Json(const std::string &value) : Json(std::string_view(value)) {}

  template <typename T>
    requires(is_vector<std::decay_t<T>>::value)
  Json(const T &values) : doc_(make_doc()) {
    init_array();
    for (const auto &value : values) push_back(Json(value));
  }

  template <typename T>
    requires(is_string_map<std::decay_t<T>>::value)
  Json(const T &values) : doc_(make_doc()) {
    init_object();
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

  static Json object();

  static Json object(std::initializer_list<Json> init) {
    return Json(init, Force::Object);
  }

  static Json array();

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

  static Json parse(std::istream &input, JsonParseOptions options);

  static Json parse(std::istream &input) {
    return parse(input, JsonParseOptions{});
  }

  static Json parse(std::istream &input, std::nullptr_t,
                    bool allow_exceptions = true,
                    bool ignore_comments = false);

  static Json parse(const char *first, const char *last, std::nullptr_t,
                    bool allow_exceptions = true,
                    bool ignore_comments = false);

  Json clone() const;

  std::string dump(int indent = -1, char indent_char = ' ',
                   bool ensure_ascii = false) const;

  bool is_null() const;
  bool is_boolean() const;
  bool is_number() const;
  bool is_number_integer() const;
  bool is_number_unsigned() const;
  bool is_number_float() const;
  bool is_string() const;
  bool is_array() const;
  bool is_object() const;

  bool is_primitive() const {
    return is_null() || is_boolean() || is_number() || is_string();
  }

  bool is_structured() const { return is_array() || is_object(); }

  value_t type() const;

  std::string type_name() const;

  size_t size() const;

  bool empty() const;

  bool contains(std::string_view key) const;

  bool contains(size_t index) const { return is_array() && index < size(); }

  Json at(std::string_view key) const;

  Json at(size_t index) const;

  Json operator[](std::string_view key) const;

  Json operator[](std::string_view key);

  Json operator[](const char *key) const {
    return (*this)[std::string_view(key ? key : "")];
  }

  Json operator[](const char *key) {
    return (*this)[std::string_view(key ? key : "")];
  }

  Json operator[](size_t index) const;

  Json operator[](size_t index);

  Json operator[](int index) const {
    return index < 0 ? Json() : (*this)[static_cast<size_t>(index)];
  }

  Json operator[](int index) {
    if (index < 0) throw std::out_of_range("JSON array index out of range");
    return (*this)[static_cast<size_t>(index)];
  }

  void push_back(const Json &value);

  void update(const Json &other);

  std::vector<std::pair<std::string, Json>> items() const;

  std::vector<Json> array_values() const;

  class iterator {
    friend class Json;

    // yyjson's iterator fields, opaque. Cursor and current are separate
    // because yyjson's are: at the end its next() answers null while its
    // cursor still names the last value.
    DocPtr doc;
    yyjson_mut_val *container = nullptr;
    yyjson_mut_val *cursor = nullptr;
    yyjson_mut_val *current = nullptr;
    yyjson_mut_val *previous = nullptr;
    size_t index = 0;
    size_t limit = 0;
    bool object = false;

    void advance();

    void remove_current();

  public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = Json;
    using difference_type = std::ptrdiff_t;
    using pointer = void;
    using reference = Json;

    iterator() = default;

    iterator(DocPtr doc, yyjson_mut_val *values);

    Json operator*() const;

    Json value() const { return **this; }

    std::string key() const;

    iterator &operator++() {
      if (current) advance();
      return *this;
    }

    iterator operator++(int) {
      iterator old = *this;
      ++(*this);
      return old;
    }

    friend bool operator==(const iterator &a, const iterator &b) {
      return a.current == b.current;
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

  iterator find(std::string_view key);

  iterator find(std::string_view key) const;

  iterator find(const char *key) {
    return find(std::string_view(key ? key : ""));
  }

  iterator find(const char *key) const {
    return find(std::string_view(key ? key : ""));
  }

  iterator erase(iterator pos);

  template <typename T> T get() const {
    using U = std::decay_t<T>;
    if constexpr (std::is_same_v<U, Json>) {
      return *this;
    } else if constexpr (std::is_same_v<U, bool>) {
      if (!is_boolean()) type_error("boolean");
      return bool_value();
    } else if constexpr (std::is_same_v<U, std::string>) {
      if (!is_string()) type_error("string");
      return std::string(string_value());
    } else if constexpr (std::is_same_v<U, std::string_view>) {
      if (!is_string()) type_error("string");
      return string_value();
    } else if constexpr (std::is_same_v<U, const char *>) {
      if (!is_string()) type_error("string");
      return string_value().data();
    } else if constexpr (std::is_enum_v<U>) {
      return static_cast<U>(get<std::underlying_type_t<U>>());
    } else if constexpr (std::is_integral_v<U>) {
      if (!is_number()) type_error("number");
      if (is_number_unsigned())
        return static_cast<U>(uint_value());
      if (is_number_integer())
        return static_cast<U>(sint_value());
      return static_cast<U>(real_value());
    } else if constexpr (std::is_floating_point_v<U>) {
      if (!is_number()) type_error("number");
      return static_cast<U>(number_value());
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

  friend bool operator==(const Json &a, const Json &b);

  friend bool operator!=(const Json &a, const Json &b) { return !(a == b); }

  friend std::ostream &operator<<(std::ostream &out, const Json &value);

  friend std::istream &operator>>(std::istream &in, Json &value);

private:
  static Json parse_impl(std::string_view text, JsonParseOptions options,
                         bool allow_exceptions);
};

} // namespace afterhours

#ifndef AH_COMPILED
#include "json_impl.h"
#endif

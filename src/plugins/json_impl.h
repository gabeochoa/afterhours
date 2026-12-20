#pragma once

// The Json bodies, and yyjson with them. Included by json.h in
// header-only mode, and by src/lib/json.cpp in compiled mode. yyjson.h
// is about 207 KiB preprocessed and was in every settings and MCP unit
// for two pointer members and an iterator struct; here it is in one
// unit, beside the yyjson.c a consumer already compiled.

#include "json.h"

#include <cstdlib>
#include <istream>
#include <ostream>
#include <sstream>
#include <utility>

#include "../../vendor/yyjson/yyjson.h"

namespace afterhours {

AH_DEF Json::Doc::~Doc() {
  if (doc) yyjson_mut_doc_free(doc);
}

AH_DEF Json::DocPtr Json::make_doc() {
  auto doc = std::make_shared<Doc>();
  doc->doc = yyjson_mut_doc_new(nullptr);
  if (!doc->doc) throw std::bad_alloc();
  return doc;
}

AH_DEF Json::DocPtr Json::wrap_doc(yyjson_mut_doc *raw) {
  auto doc = std::make_shared<Doc>();
  doc->doc = raw;
  return doc;
}

AH_DEF yyjson_mut_val *Json::checked(yyjson_mut_val *value) {
  if (!value) throw std::bad_alloc();
  return value;
}

AH_DEF yyjson_mut_val *Json::copy_into(yyjson_mut_doc *target, const Json &src) {
  if (!src.val_) return checked(yyjson_mut_null(target));
  return checked(yyjson_mut_val_mut_copy(target, src.val_));
}

AH_DEF void Json::assign_from(const Json &other) {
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

AH_DEF void Json::init_root(yyjson_mut_val *value) {
  val_ = checked(value);
  yyjson_mut_doc_set_root(raw_doc(), val_);
}

// The template constructors' one non-template step each, so a unit
// building a Json from an int or a vector names no yyjson function.
AH_DEF void Json::init_int(int64_t value) {
  init_root(yyjson_mut_int(raw_doc(), value));
}

AH_DEF void Json::init_uint(uint64_t value) {
  init_root(yyjson_mut_uint(raw_doc(), value));
}

AH_DEF void Json::init_real(double value) {
  init_root(yyjson_mut_real(raw_doc(), value));
}

AH_DEF void Json::init_array() { init_root(yyjson_mut_arr(raw_doc())); }

AH_DEF void Json::init_object() { init_root(yyjson_mut_obj(raw_doc())); }

// And get<T>'s, under the type checks the template already made.
AH_DEF bool Json::bool_value() const { return yyjson_mut_get_bool(val_); }

AH_DEF std::string_view Json::string_value() const {
  return std::string_view(yyjson_mut_get_str(val_),
                          yyjson_mut_get_len(val_));
}

AH_DEF int64_t Json::sint_value() const { return yyjson_mut_get_sint(val_); }

AH_DEF uint64_t Json::uint_value() const { return yyjson_mut_get_uint(val_); }

AH_DEF double Json::real_value() const { return yyjson_mut_get_real(val_); }

AH_DEF double Json::number_value() const { return yyjson_mut_get_num(val_); }

AH_DEF bool Json::is_object_pair(const Json &value) {
  if (!value.is_array() || value.size() != 2) return false;
  yyjson_mut_val *first = yyjson_mut_arr_get(value.val_, 0);
  return first && yyjson_mut_is_str(first);
}

AH_DEF Json::Json(std::initializer_list<Json> init, Force force) : doc_(make_doc()) {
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

AH_DEF void Json::type_error(const char *wanted) const {
  throw JsonError(std::string("JSON type error: expected ") + wanted +
                  ", got " + type_name());
}

AH_DEF Json::Json() : doc_(make_doc()) { init_root(yyjson_mut_null(raw_doc())); }

AH_DEF Json::Json(bool value) : doc_(make_doc()) {
  init_root(yyjson_mut_bool(raw_doc(), value));
}

AH_DEF Json::Json(const char *value) : doc_(make_doc()) {
  if (!value) {
    init_root(yyjson_mut_null(raw_doc()));
  } else {
    init_root(yyjson_mut_strncpy(raw_doc(), value, std::string_view(value).size()));
  }
}

AH_DEF Json::Json(std::string_view value) : doc_(make_doc()) {
  init_root(yyjson_mut_strncpy(raw_doc(), value.data(), value.size()));
}

AH_DEF Json Json::object() {
  Json result;
  yyjson_mut_set_obj(result.val_);
  return result;
}

AH_DEF Json Json::array() {
  Json result;
  yyjson_mut_set_arr(result.val_);
  return result;
}

AH_DEF Json Json::parse(std::istream &input, JsonParseOptions options) {
  std::stringstream buffer;
  buffer << input.rdbuf();
  return parse_impl(buffer.str(), options, true);
}

AH_DEF Json Json::parse(std::istream &input, std::nullptr_t,
                        bool allow_exceptions, bool ignore_comments) {
  JsonParseOptions options;
  options.allow_comments = ignore_comments;
  std::stringstream buffer;
  buffer << input.rdbuf();
  return parse_impl(buffer.str(), options, allow_exceptions);
}

AH_DEF Json Json::parse(const char *first, const char *last, std::nullptr_t,
                        bool allow_exceptions, bool ignore_comments) {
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

AH_DEF Json Json::clone() const {
  auto doc = make_doc();
  yyjson_mut_val *copy = copy_into(doc->doc, *this);
  yyjson_mut_doc_set_root(doc->doc, copy);
  return Json(std::move(doc), copy);
}

AH_DEF std::string Json::dump(int indent, char indent_char,
                              bool ensure_ascii) const {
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

AH_DEF bool Json::is_null() const { return !val_ || yyjson_mut_is_null(val_); }

AH_DEF bool Json::is_boolean() const { return val_ && yyjson_mut_is_bool(val_); }

AH_DEF bool Json::is_number() const { return val_ && yyjson_mut_is_num(val_); }

AH_DEF bool Json::is_number_integer() const {
  return val_ && (yyjson_mut_is_sint(val_) || yyjson_mut_is_uint(val_));
}

AH_DEF bool Json::is_number_unsigned() const { return val_ && yyjson_mut_is_uint(val_); }

AH_DEF bool Json::is_number_float() const { return val_ && yyjson_mut_is_real(val_); }

AH_DEF bool Json::is_string() const { return val_ && yyjson_mut_is_str(val_); }

AH_DEF bool Json::is_array() const { return val_ && yyjson_mut_is_arr(val_); }

AH_DEF bool Json::is_object() const { return val_ && yyjson_mut_is_obj(val_); }

AH_DEF Json::value_t Json::type() const {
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

AH_DEF std::string Json::type_name() const {
  if (is_null()) return "null";
  if (is_boolean()) return "boolean";
  if (is_number()) return "number";
  if (is_string()) return "string";
  if (is_array()) return "array";
  if (is_object()) return "object";
  return "discarded";
}

AH_DEF size_t Json::size() const {
  if (is_array() || is_object()) return yyjson_mut_get_len(val_);
  return is_null() ? 0 : 1;
}

AH_DEF bool Json::empty() const {
  if (is_null()) return true;
  if (is_string()) return yyjson_mut_get_len(val_) == 0;
  if (is_structured()) return size() == 0;
  return false;
}

AH_DEF bool Json::contains(std::string_view key) const {
  return is_object() &&
         yyjson_mut_obj_getn(val_, key.data(), key.size()) != nullptr;
}

AH_DEF Json Json::at(std::string_view key) const {
  if (!is_object()) type_error("object");
  yyjson_mut_val *found = yyjson_mut_obj_getn(val_, key.data(), key.size());
  if (!found) throw std::out_of_range("JSON object key not found");
  return Json(doc_, found);
}

AH_DEF Json Json::at(size_t index) const {
  if (!is_array()) type_error("array");
  yyjson_mut_val *found = yyjson_mut_arr_get(val_, index);
  if (!found) throw std::out_of_range("JSON array index out of range");
  return Json(doc_, found);
}

AH_DEF Json Json::operator[](std::string_view key) const {
  if (!is_object()) return Json();
  yyjson_mut_val *found = yyjson_mut_obj_getn(val_, key.data(), key.size());
  return found ? Json(doc_, found) : Json();
}

AH_DEF Json Json::operator[](std::string_view key) {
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
  if (!yyjson_mut_obj_add(val_, key_val, child)) throw std::bad_alloc();
  return Json(doc_, child);
}

AH_DEF Json Json::operator[](size_t index) const {
  if (!is_array()) return Json();
  yyjson_mut_val *found = yyjson_mut_arr_get(val_, index);
  return found ? Json(doc_, found) : Json();
}

AH_DEF Json Json::operator[](size_t index) {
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

AH_DEF void Json::push_back(const Json &value) {
  if (!val_) {
    doc_ = make_doc();
    init_root(yyjson_mut_arr(raw_doc()));
  }
  if (is_null()) yyjson_mut_set_arr(val_);
  if (!is_array()) type_error("array");
  if (!yyjson_mut_arr_append(val_, copy_into(raw_doc(), value)))
    throw std::bad_alloc();
}

AH_DEF void Json::update(const Json &other) {
  if (!other.is_object()) other.type_error("object");
  if (!val_) {
    doc_ = make_doc();
    init_root(yyjson_mut_obj(raw_doc()));
  }
  if (is_null()) yyjson_mut_set_obj(val_);
  if (!is_object()) type_error("object");
  for (auto &[key, value] : other.items()) (*this)[key] = value;
}

AH_DEF std::vector<std::pair<std::string, Json>> Json::items() const {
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

AH_DEF std::vector<Json> Json::array_values() const {
  std::vector<Json> result;
  if (!is_array()) return result;
  result.reserve(size());
  yyjson_mut_arr_iter iter = yyjson_mut_arr_iter_with(val_);
  yyjson_mut_val *value = nullptr;
  while ((value = yyjson_mut_arr_iter_next(&iter)) != nullptr)
    result.push_back(Json(doc_, value));
  return result;
}

// yyjson's iterators are structs, and holding one by value is what put
// yyjson.h in every consumer. The header holds their fields as opaque
// pointers and counts instead, and each step rebuilds the struct,
// calls yyjson, and writes the fields back. Cursor and current are
// separate because yyjson's are: at the end, next() answers null while
// its cursor still names the last value, and erase() is written
// against exactly that.
AH_DEF void Json::iterator::advance() {
  if (object) {
    yyjson_mut_obj_iter iter{index, limit, cursor, previous, container};
    current = yyjson_mut_obj_iter_next(&iter);
    index = iter.idx;
    limit = iter.max;
    cursor = iter.cur;
    previous = iter.pre;
  } else {
    yyjson_mut_arr_iter iter{index, limit, cursor, previous, container};
    current = yyjson_mut_arr_iter_next(&iter);
    index = iter.idx;
    limit = iter.max;
    cursor = iter.cur;
    previous = iter.pre;
  }
}

AH_DEF void Json::iterator::remove_current() {
  if (object) {
    yyjson_mut_obj_iter iter{index, limit, cursor, previous, container};
    yyjson_mut_obj_iter_remove(&iter);
    index = iter.idx;
    limit = iter.max;
    cursor = iter.cur;
    previous = iter.pre;
  } else {
    yyjson_mut_arr_iter iter{index, limit, cursor, previous, container};
    yyjson_mut_arr_iter_remove(&iter);
    index = iter.idx;
    limit = iter.max;
    cursor = iter.cur;
    previous = iter.pre;
  }
}

AH_DEF Json::iterator::iterator(DocPtr doc, yyjson_mut_val *values)
    : doc(std::move(doc)) {
  if (!values) return;
  if (yyjson_mut_is_arr(values)) {
    const yyjson_mut_arr_iter iter = yyjson_mut_arr_iter_with(values);
    container = iter.arr;
    cursor = iter.cur;
    previous = iter.pre;
    index = iter.idx;
    limit = iter.max;
    advance();
  } else if (yyjson_mut_is_obj(values)) {
    object = true;
    const yyjson_mut_obj_iter iter = yyjson_mut_obj_iter_with(values);
    container = iter.obj;
    cursor = iter.cur;
    previous = iter.pre;
    index = iter.idx;
    limit = iter.max;
    advance();
  }
}

AH_DEF Json Json::iterator::operator*() const {
  yyjson_mut_val *value =
      object ? yyjson_mut_obj_iter_get_val(current) : current;
  return Json(doc, value);
}

AH_DEF std::string Json::iterator::key() const {
  if (!object || !current) return {};
  return std::string(yyjson_mut_get_str(current),
                     yyjson_mut_get_len(current));
}

AH_DEF Json::iterator Json::find(std::string_view key) {
  if (!is_object()) return end();
  for (auto it = begin(); it != end(); ++it) {
    if (it.key() == key) return it;
  }
  return end();
}

AH_DEF Json::iterator Json::find(std::string_view key) const {
  if (!is_object()) return end();
  for (auto it = begin(); it != end(); ++it) {
    if (it.key() == key) return it;
  }
  return end();
}

AH_DEF Json::iterator Json::erase(iterator pos) {
  if (!pos.current) return end();
  if (pos.object) {
    if (!is_object() || pos.container != val_)
      throw std::out_of_range("JSON object iterator out of range");
  } else {
    if (!is_array() || pos.container != val_)
      throw std::out_of_range("JSON array iterator out of range");
  }
  pos.remove_current();
  pos.advance();
  return pos;
}

AH_DEF bool operator==(const Json &a, const Json &b) {
  if (a.val_ == b.val_) return true;
  if (!a.val_ || !b.val_) return a.is_null() && b.is_null();
  return yyjson_mut_equals(a.val_, b.val_);
}

AH_DEF std::ostream &operator<<(std::ostream &out, const Json &value) {
  return out << value.dump();
}

AH_DEF std::istream &operator>>(std::istream &in, Json &value) {
  std::stringstream buffer;
  buffer << in.rdbuf();
  value = Json::parse(buffer.str());
  return in;
}

AH_DEF Json Json::parse_impl(std::string_view text, JsonParseOptions options,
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

} // namespace afterhours

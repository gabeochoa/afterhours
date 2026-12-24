#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace afterhours {
namespace text_input {

// Chunks are zero-copy; flattened() caches once per mutation.
// Byte offsets only: callers land on grapheme boundaries.
template <typename T>
concept TextStorage = requires(T storage, const T const_storage, size_t pos,
                               const std::string &str) {
  { const_storage.size() } -> std::convertible_to<size_t>;
  { const_storage.flattened() } -> std::convertible_to<std::string_view>;
  { const_storage.substr(pos, pos) } -> std::same_as<std::string>;
  { const_storage.at(pos) } -> std::same_as<char>;
  const_storage.for_each_chunk([](std::string_view) {});
  { storage.insert(pos, str) } -> std::same_as<void>;
  { storage.erase(pos, size_t{}) } -> std::same_as<void>;
  { storage.clear() } -> std::same_as<void>;
};

struct StringStorage {
  std::string data;

  StringStorage() = default;
  explicit StringStorage(const std::string &s) : data(s) {}

  std::string str() const { return data; }
  std::string_view flattened() const { return data; }
  size_t size() const { return data.size(); }
  bool empty() const { return data.empty(); }
  char at(size_t pos) const { return pos < data.size() ? data[pos] : '\0'; }
  std::string substr(size_t pos, size_t len) const {
    pos = std::min(pos, data.size());
    return data.substr(pos, std::min(len, data.size() - pos));
  }
  template <typename Fn> void for_each_chunk(Fn &&fn) const {
    if (!data.empty())
      fn(std::string_view(data));
  }
  void insert(size_t pos, std::string_view s) {
    data.insert(std::min(pos, data.size()), s);
  }
  void erase(size_t pos, size_t len) {
    pos = std::min(pos, data.size());
    data.erase(pos, std::min(len, data.size() - pos));
  }
  void clear() { data.clear(); }
};

// Caret gap for owned documents; string-bound imm widgets still flatten.
struct GapBufferStorage {
  GapBufferStorage() : buffer(4096), gap_end(4096) {}
  explicit GapBufferStorage(std::string_view initial) { assign(initial); }

  void assign(std::string_view text) {
    buffer.assign(text.size() + 4096, '\0');
    std::memcpy(buffer.data(), text.data(), text.size());
    gap_start = text.size();
    gap_end = buffer.size();
    flat_valid = false;
  }

  size_t size() const { return buffer.size() - (gap_end - gap_start); }
  bool empty() const { return size() == 0; }
  char at(size_t pos) const {
    if (pos >= size())
      return '\0';
    return pos < gap_start ? buffer[pos] : buffer[gap_end + pos - gap_start];
  }

  template <typename Fn> void for_each_chunk(Fn &&fn) const {
    if (gap_start > 0)
      fn(std::string_view(buffer.data(), gap_start));
    if (buffer.size() > gap_end)
      fn(std::string_view(buffer.data() + gap_end, buffer.size() - gap_end));
  }

  std::string substr(size_t pos, size_t len) const {
    pos = std::min(pos, size());
    len = std::min(len, size() - pos);
    std::string out(len, '\0');
    const size_t before = pos < gap_start ? std::min(len, gap_start - pos) : 0;
    if (before)
      std::memcpy(out.data(), buffer.data() + pos, before);
    if (len > before)
      std::memcpy(out.data() + before,
                  buffer.data() + gap_end + (pos + before - gap_start),
                  len - before);
    return out;
  }

  // Cached copy; chunks avoid it entirely.
  std::string_view flattened() const {
    if (!flat_valid) {
      flat.resize(size());
      if (gap_start)
        std::memcpy(flat.data(), buffer.data(), gap_start);
      if (buffer.size() > gap_end)
        std::memcpy(flat.data() + gap_start, buffer.data() + gap_end,
                    buffer.size() - gap_end);
      flat_valid = true;
    }
    return flat;
  }
  std::string str() const { return std::string(flattened()); }

  void insert(size_t pos, std::string_view text) {
    if (text.empty())
      return;
    // A view into our own chunks wouldn't survive moving the gap.
    std::string owned;
    if (text.data() >= buffer.data() &&
        text.data() < buffer.data() + buffer.size()) {
      owned = text;
      text = owned;
    }
    move_gap(std::min(pos, size()));
    ensure_capacity(text.size());
    std::memcpy(buffer.data() + gap_start, text.data(), text.size());
    gap_start += text.size();
    flat_valid = false;
  }

  void erase(size_t pos, size_t len) {
    pos = std::min(pos, size());
    len = std::min(len, size() - pos);
    if (len == 0)
      return;
    if (pos + len == gap_start) {
      gap_start = pos; // backspace: the gap just swallows it
    } else {
      move_gap(pos);
      gap_end += len;
    }
    flat_valid = false;
  }

  void clear() {
    gap_start = 0;
    gap_end = buffer.size();
    flat_valid = false;
  }

  void reserve(size_t capacity) {
    if (capacity > buffer.size())
      ensure_capacity(capacity - size());
  }

  size_t gap_offset() const { return gap_start; }
  size_t capacity() const { return buffer.size(); }
  size_t gap_moves() const { return moves; }
  size_t reallocations() const { return reallocs; }

private:
  void move_gap(size_t pos) {
    if (pos == gap_start)
      return;
    ++moves;
    if (pos < gap_start) {
      const size_t shift = gap_start - pos;
      std::memmove(&buffer[gap_end - shift], &buffer[pos], shift);
      gap_end -= shift;
      gap_start = pos;
    } else {
      const size_t shift = pos - gap_start;
      std::memmove(&buffer[gap_start], &buffer[gap_end], shift);
      gap_start += shift;
      gap_end += shift;
    }
  }

  void ensure_capacity(size_t needed) {
    const size_t gap = gap_end - gap_start;
    if (gap >= needed)
      return;
    ++reallocs;
    const size_t current = buffer.size();
    const size_t grown = std::max({current * 2, current + needed - gap, size_t{4096}});
    std::vector<char> next(grown);
    if (gap_start)
      std::memcpy(next.data(), buffer.data(), gap_start);
    const size_t after = current - gap_end;
    if (after)
      std::memcpy(next.data() + grown - after, buffer.data() + gap_end, after);
    gap_end = grown - after;
    buffer = std::move(next);
  }

  std::vector<char> buffer;
  size_t gap_start = 0;
  size_t gap_end = 0;
  size_t moves = 0;
  size_t reallocs = 0;
  mutable std::string flat;
  mutable bool flat_valid = false;
};

static_assert(TextStorage<StringStorage>);
static_assert(TextStorage<GapBufferStorage>);

} // namespace text_input
} // namespace afterhours

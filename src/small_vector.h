#pragma once

#include <array>
#include <cstddef>
#include <vector>

namespace afterhours {

// Stack first, heap only past N.
template <typename T, size_t N>
struct SmallVector {
  std::array<T, N> stack_buf;
  size_t len = 0;
  std::vector<T> heap_buf;

  void push_back(T val) {
    if (len < N) {
      stack_buf[len++] = val;
    } else {
      if (heap_buf.empty())
        heap_buf.assign(stack_buf.begin(), stack_buf.begin() + len);
      heap_buf.push_back(val);
      len++;
    }
  }
  T *data() { return len <= N ? stack_buf.data() : heap_buf.data(); }
  const T *data() const { return len <= N ? stack_buf.data() : heap_buf.data(); }
  size_t size() const { return len; }
  bool empty() const { return len == 0; }
  T &operator[](size_t i) { return data()[i]; }
  const T &operator[](size_t i) const { return data()[i]; }
  T *begin() { return data(); }
  T *end() { return data() + len; }
  const T *begin() const { return data(); }
  const T *end() const { return data() + len; }
};

} // namespace afterhours

#pragma once

#include <bitset>
#include <functional>
#include <random>

#include "function_ref.h"

namespace bitset_utils {

template <typename T, typename E> void set(T &bitset, E enum_value) {
  bitset.set(static_cast<int>(enum_value));
}

template <typename T, typename E> void reset(T &bitset, E enum_value) {
  bitset.reset(static_cast<int>(enum_value));
}

template <typename T, typename E> bool test(const T &bitset, E enum_value) {
  return bitset.test(static_cast<int>(enum_value));
}

template <typename T> int index_of_nth_set_bit(const T &bitset, const int n) {
  int count = 0;
  for (size_t i = 0; i < bitset.size(); ++i) {
    if (bitset.test(i)) {
      if (++count == n) {
        return static_cast<int>(i);
      }
    }
  }
  return -1; // Return -1 if the nth set bit is not found
}

template <size_t N>
int get_random_boolean_bit(const std::bitset<N> &bitset,
                           std::mt19937 &generator, size_t max_value = N,
                           bool value = true) {
  std::vector<int> enabled_indices;
  for (size_t i = 0; i < max_value; ++i) {
    if (bitset.test(i) == value) {
      enabled_indices.push_back(static_cast<int>(i));
    }
  }

  if (enabled_indices.empty()) {
    // No bits are enabled, return -1 or handle the error as needed.
    return -1;
  }
  const auto enabled_count = static_cast<size_t>(enabled_indices.size());
  std::uniform_int_distribution<size_t> dist(0, enabled_count - 1);
  const auto random_index = dist(generator);
  return enabled_indices[random_index];
}

template <size_t N>
int get_random_enabled_bit(const std::bitset<N> &bitset,
                           std::mt19937 &generator, size_t max_value = N) {
  return get_random_boolean_bit(bitset, generator, max_value, true);
}
template <size_t N>
int get_random_disabled_bit(const std::bitset<N> &bitset,
                            std::mt19937 &generator, size_t max_value = N) {
  return get_random_boolean_bit(bitset, generator, max_value, false);
}

template <size_t N>
int get_next_boolean_bit(const std::bitset<N> &bitset, size_t start = 0,
                         bool value = true) {
  for (size_t i = start; i < start + bitset.size(); ++i) {
    size_t index = i % bitset.size();
    if (bitset.test(index) == value) {
      return (int)index;
    }
  }
  return -1;
}

template <size_t N> int get_first_enabled_bit(const std::bitset<N> &bitset) {
  return get_next_boolean_bit(bitset, 0, true);
}

template <size_t N> int get_first_disabled_bit(const std::bitset<N> &bitset) {
  return get_next_boolean_bit(bitset, 0, false);
}

template <size_t N>
int get_next_disabled_bit(const std::bitset<N> &bitset, size_t start) {
  return get_next_boolean_bit(bitset, start, false);
}

// TODO combine these
enum struct ForEachFlow {
  NormalFlow = 0,
  Continue = 1,
  Break = 2,
};

namespace detail {

inline void for_each_enabled_bit_core(
    size_t size, afterhours::FunctionRef<bool(size_t)> enabled,
    afterhours::FunctionRef<ForEachFlow(size_t)> cb) {
  for (size_t i = 0; i < size; ++i) {
    if (enabled(i)) {
      ForEachFlow fef = cb(i);
      switch (fef) {
      case ForEachFlow::NormalFlow:
      case ForEachFlow::Continue:
        break;
      case ForEachFlow::Break:
        return;
      }
    }
  }
}

} // namespace detail

template <size_t N, typename Cb>
void for_each_enabled_bit(const std::bitset<N> &bitset, Cb &&cb) {
  detail::for_each_enabled_bit_core(
      bitset.size(), [&](size_t i) { return bitset.test(i); }, cb);
}

}; // namespace bitset_utils

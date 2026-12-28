
#pragma once

#include <cassert>
#include <concepts>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <memory>
#include <string_view>
#include <utility>

#include "core/base_component.h"
#include "core/entity_query.h"
#include "core/system.h"
#include "type_name.h"

#include "host_types.h"

namespace afterhours {

// raylib MemAlloc/MemFree equivalents for interop with raylib-owned
// buffers (LoadFileData-style APIs). Prefer std::vector in new code.
inline void *mem_alloc(unsigned int size) { return std::malloc(size); }
inline void mem_free(void *ptr) { std::free(ptr); }

// printf-style formatting returning an owned string (raylib TextFormat
// returns a shared static buffer; this cannot dangle).
inline std::string text_format(const char *fmt, ...) {
  char buf[1024];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  return std::string(buf);
}

// Codepoint count of UTF-8 text (raylib TextLength semantics).
inline int text_length(const char *text) {
  if (!text)
    return 0;
  int count = 0;
  for (const unsigned char *p =
           reinterpret_cast<const unsigned char *>(text);
       *p; p++)
    if ((*p & 0xC0) != 0x80)
      count++;
  return count;
}
} // namespace afterhours

namespace afterhours {

// TODO move into a dedicated file?
namespace util {
template <class... Ts> struct overloaded : Ts... {
  using Ts::operator()...;
};

template <class... Ts> overloaded(Ts...) -> overloaded<Ts...>;

template <typename T> int sgn(const T val) {
  return (T(0) < val) - (val < T(0));
}

} // namespace util
} // namespace afterhours

#include "plugin.h"

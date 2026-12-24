#pragma once

namespace afterhours {

// External tracker owns input. Below UI+input (keyboard bypasses context);
// counted claims. Use UIContext claim/release, not these directly.
namespace external_input {

namespace detail {
inline int &owners() {
  static int n = 0;
  return n;
}
} // namespace detail

inline bool owned() { return detail::owners() > 0; }

inline void claim() { ++detail::owners(); }

// Floor zero: negative would disable later claims.
inline void release() {
  if (detail::owners() > 0)
    --detail::owners();
}

} // namespace external_input
} // namespace afterhours

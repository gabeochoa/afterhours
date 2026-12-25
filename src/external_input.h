#pragma once

namespace afterhours {

// Counted claims below UI+input; use UIContext form.
namespace external_input {

namespace detail {
inline int &owners() {
  static int n = 0;
  return n;
}
}

inline bool owned() { return detail::owners() > 0; }

inline void claim() { ++detail::owners(); }

// Floor zero: negative disables later claims.
inline void release() {
  if (detail::owners() > 0)
    --detail::owners();
}

}
}

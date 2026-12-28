#pragma once

namespace afterhours::external_input {

// Counted claims below UI+input; use UIContext form.
namespace detail {
inline int owners = 0;
}

inline bool owned() { return detail::owners > 0; }
inline void claim() { ++detail::owners; }

// Floor zero: negative disables later claims.
inline void release() {
  if (detail::owners > 0)
    --detail::owners;
}

} // namespace afterhours::external_input

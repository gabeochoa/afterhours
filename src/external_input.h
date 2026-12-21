#pragma once

namespace afterhours {

// Input belongs to something outside the app for a while -- a native menu
// tracking in AppKit's nested run loop is the case this exists for.
//
// The state lives below both the UI plugin and the input plugin, the way
// mouse_edges.h does, because neither one owns the whole answer. The UI
// context claims and releases ownership (it knows a tracker is up), but
// the keyboard reaches text fields through input:: directly, without ever
// passing through a context. A flag only the context could see would stop
// hover and let Escape type into a field underneath the menu.
//
// Counted rather than a bool: two contexts, or a menu opened from a menu,
// must not hand input back when the first of them closes. Claims are the
// UI context's job (ui::UIContext::claim_pointer_ownership) -- calling
// these directly skips clearing hot/active and draining the keyboard on
// the way out, which is most of the point.
namespace external_input {

namespace detail {
inline int &owners() {
  static int n = 0;
  return n;
}
} // namespace detail

inline bool owned() { return detail::owners() > 0; }

inline void claim() { ++detail::owners(); }

// Floors at zero. An unbalanced release is a caller bug, but a negative
// count would make every later claim silently do nothing.
inline void release() {
  if (detail::owners() > 0)
    --detail::owners();
}

} // namespace external_input
} // namespace afterhours

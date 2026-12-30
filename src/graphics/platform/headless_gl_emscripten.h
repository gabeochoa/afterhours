#pragma once

namespace afterhours::graphics {

// The web only has the canvas backend. This keeps RaylibHeadless compiling, and
// init() fails if it's somehow selected.
struct HeadlessGL {
  bool init(int, int) { return false; }
  void *get_proc_address() { return nullptr; }
  void make_current() {}
  void shutdown() {}
};

} // namespace afterhours::graphics

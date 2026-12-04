#pragma once
#ifdef _WIN32

namespace afterhours::graphics {

// Windows headless GL context. Implementations live in
// headless_gl_windows.cpp so this header never pulls <windows.h> into
// translation units that also include raylib.h (wingdi.h's Rectangle
// collides with raylib::Rectangle).
// Set raylib's internal isGpuReady flag so headless font/texture uploads
// proceed. Defined in headless_gl_windows.cpp, which has <windows.h>
// available. See the Windows branch of RaylibHeadless::try_load_default_font.
void mark_gpu_ready_windows();

// raylib rtext.c's internal LoadFontDefault (not in the public header):
// returns the default Font by value, i.e. the callee takes a hidden sret
// pointer in the first register (matching GetFontDefault's shape, verified
// against the static library). Declared by that ABI shape so no raylib
// header is needed here; resolves against the statically linked
// libraylib.a.
extern "C" void LoadFontDefault(void *sret);

struct HeadlessGLWindows {
  void *window_ = nullptr;
  void *dc_ = nullptr;
  void *context_ = nullptr;
  bool init(int width, int height);
  void *get_proc_address();
  void make_current();
  void shutdown();
};

} // namespace afterhours::graphics

#endif

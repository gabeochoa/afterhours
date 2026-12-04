#include "headless_gl_windows.h"

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>
// windows.h leaks far/near macros that break code using those identifiers.
#ifdef far
#undef far
#endif
#ifdef near
#undef near
#endif

namespace afterhours::graphics {

namespace detail {
/// Function loader for GLAD - resolves GL entry points from the current
/// context (wglGetProcAddress) with a fallback to opengl32.dll for the core
/// functions wglGetProcAddress does not return.
inline void *windows_gl_get_proc_address(const char *name) {
  auto *p = (void *)wglGetProcAddress(name);
  if (p)
    return p;
  static HMODULE opengl32 = GetModuleHandleA("opengl32.dll");
  if (!opengl32)
    opengl32 = LoadLibraryA("opengl32.dll");
  return opengl32 ? (void *)GetProcAddress(opengl32, name) : nullptr;
}
} // namespace detail

// raylib rcore's internal flag (C linkage, one byte in BSS; its users compare
// it with cmpb). A statically linked PE exports nothing, so GetProcAddress
// cannot find it the way dlsym does; reference it directly instead. Valid
// because the Windows build always static-links the vendored libraylib.a.
extern "C" bool isGpuReady;

void mark_gpu_ready_windows() { isGpuReady = true; }

bool HeadlessGLWindows::init(int width, int height) {
  (void)width;
  (void)height; // Context is resolution-independent

  static bool class_registered = false;
  if (!class_registered) {
    WNDCLASSA wc{};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "AfterhoursHeadlessGL";
    if (!RegisterClassA(&wc)) {
      DWORD err = GetLastError();
      if (err != ERROR_CLASS_ALREADY_EXISTS)
        return false;
    }
    class_registered = true;
  }

  HWND window = CreateWindowExA(
      0, "AfterhoursHeadlessGL", "AfterhoursHeadlessGL", 0, 0, 0, 1, 1,
      nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
  if (!window)
    return false;

  HDC dc = GetDC(window);
  if (!dc)
    return false;

  PIXELFORMATDESCRIPTOR pfd{};
  pfd.nSize = (WORD)sizeof(pfd);
  pfd.nVersion = 1;
  pfd.dwFlags = PFD_SUPPORT_OPENGL | PFD_DRAW_TO_WINDOW | PFD_DOUBLEBUFFER |
                PFD_TYPE_RGBA;
  pfd.iPixelType = PFD_TYPE_RGBA;
  pfd.cColorBits = 24;
  pfd.cDepthBits = 24;
  pfd.cStencilBits = 8;
  pfd.iLayerType = PFD_MAIN_PLANE;

  int pf = ChoosePixelFormat(dc, &pfd);
  if (!pf || !SetPixelFormat(dc, pf, &pfd))
    return false;

  HGLRC legacy = wglCreateContext(dc);
  if (!legacy)
    return false;
  // wglGetProcAddress needs a current context to resolve extensions.
  if (!wglMakeCurrent(dc, legacy))
    return false;

  // Prefer a modern core context (3.3) for raylib's shaders; fall back to
  // the legacy context when the driver does not expose the ARB entry point.
  using CreateContextAttribsARBFn = HGLRC(WINAPI *)(HGLRC, int, const int *);
  auto *create_attribs =
      (CreateContextAttribsARBFn)detail::windows_gl_get_proc_address(
          "wglCreateContextAttribsARB");
  if (create_attribs) {
#ifndef WGL_CONTEXT_MAJOR_VERSION_ARB
#define WGL_CONTEXT_MAJOR_VERSION_ARB 0x2091
#endif
#ifndef WGL_CONTEXT_MINOR_VERSION_ARB
#define WGL_CONTEXT_MINOR_VERSION_ARB 0x2092
#endif
#ifndef WGL_CONTEXT_PROFILE_MASK_ARB
#define WGL_CONTEXT_PROFILE_MASK_ARB 0x2093
#endif
#ifndef WGL_CONTEXT_CORE_PROFILE_BIT_ARB
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB 0x0001
#endif
    const int attribs[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
        WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        0,
    };
    // Pass NULL as the share context: a compatibility (1.1) context cannot
    // share with a 3.3 core context, and the ARB call does not need the
    // temporary context to be current to create the new one.
    HGLRC modern = create_attribs(nullptr, 0, attribs);
    if (modern) {
      if (!wglMakeCurrent(dc, modern)) {
        wglDeleteContext(modern);
        modern = nullptr;
      }
    }
    if (modern) {
      wglDeleteContext(legacy);
      window_ = window;
      dc_ = dc;
      context_ = modern;
      return true;
    }
  }

  // Legacy context is already current from the extension lookup above.
  window_ = window;
  dc_ = dc;
  context_ = legacy;
  return true;
}

void *HeadlessGLWindows::get_proc_address() {
  return (void *)detail::windows_gl_get_proc_address;
}

void HeadlessGLWindows::make_current() {
  if (dc_ && context_)
    wglMakeCurrent((HDC)dc_, (HGLRC)context_);
}

void HeadlessGLWindows::shutdown() {
  if (context_) {
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext((HGLRC)context_);
    context_ = nullptr;
  }
  if (dc_ && window_) {
    ReleaseDC((HWND)window_, (HDC)dc_);
    dc_ = nullptr;
  }
  if (window_) {
    DestroyWindow((HWND)window_);
    window_ = nullptr;
  }
}

} // namespace afterhours::graphics

#endif

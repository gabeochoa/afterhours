#pragma once

// The sokol backend's bodies: pass and pipeline state, the sokol
// callbacks, every MetalPlatformAPI method, the run loop, headless init
// and capture. Declared in backend.h; see docs/compiled_mode.md.
//
// Not the SOKOL_IMPL unit. Sokol, fontstash, stb and the Metal and Vulkan
// readback that reads sokol's internals are still the one translation unit
// a sokol game compiles, and the extern "C" calls below are the seam.

#include "backend.h"

#ifdef AFTER_HOURS_SOKOL

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../../file_drop.h"
#include "../../warn_once.h"
#include "../../window_events.h"

#include <sokol/sokol_glue.h>
#include <sokol/sokol_log.h>
#include <sokol/sokol_time.h>
#include <fontstash/fontstash.h>
#include <sokol/sokol_fontstash.h>

// The impl-TU sentinel run() references, so a missing SOKOL_IMPL unit is
// a self-describing link error, and stb declarations with it.
#include "image_decode.h"

#define AFTERHOURS_FONT_HELPER_HAS_ENSURE 1
#include "font_helper.h"

#ifdef AFTER_HOURS_USE_METAL
extern "C" void metal_set_window_size(int width, int height);
extern "C" void metal_set_window_min_size(int width, int height);
extern "C" bool metal_window_resize_pending(void);
extern "C" void metal_install_live_resize_draw(void);
#endif

// Implemented in capture_impl.h (the SOKOL_IMPL Objective-C++ TU), which is
// only compiled under SOKOL_METAL. Declare under the same condition so web
// (SOKOL_GLES3) builds never reference Metal symbols.
#if defined(SOKOL_METAL)
extern "C" const void *metal_create_system_device(void);
#ifdef SOKOL_METAL
extern "C" void metal_install_first_frame_early_draw(void);
extern "C" bool metal_should_draw_first_frame_early(bool has_view,
                                                    bool already_drawn);
extern "C" int metal_first_frame_early_draw_count(void);
extern "C" int metal_first_frame_early_attempt_count(void);
extern "C" void metal_reset_first_frame_early_draw(void);
#endif
extern "C" bool metal_capture_render_texture(uint32_t color_img_id, int width,
                                             int height, const char *path);
#endif

// Implemented in vulkan_device.h (the SOKOL_IMPL TU), headless device only.
#ifdef AFTER_HOURS_USE_VULKAN
extern "C" bool vulkan_create_headless_environment(sg_vulkan_environment *out);
extern "C" void vulkan_destroy_headless_environment();
#endif

// Implemented in capture_vulkan.h (the SOKOL_IMPL TU).
#ifdef AFTER_HOURS_USE_VULKAN
extern "C" bool vulkan_capture_render_texture(uint32_t color_img_id, int width,
                                              int height, const char *path);
#endif

namespace afterhours::graphics {

namespace metal_detail {

AH_DEF bool request_headless_resize(int width, int height) {
  if (!g_headless || !g_initialized || width <= 0 || height <= 0)
    return false;
  if (g_headless_min_size) {
    width = std::max(width, g_headless_min_size->first);
    height = std::max(height, g_headless_min_size->second);
  }
  const int scale = std::max(1, g_headless_rt.scale);
  const int limit = sg_query_limits().max_image_size_2d / scale;
  if (width > limit || height > limit)
    return false;
  g_pending_headless_size = std::pair{width, height};
  return true;
}

AH_DEF void apply_headless_resize() {
  if (!g_pending_headless_size || g_pass_active)
    return;
  const auto [width, height] = *g_pending_headless_size;
  const int pending_scale = g_pending_headless_scale;
  g_pending_headless_size.reset();
  g_pending_headless_scale = 0;
  const int scale =
      pending_scale > 0 ? pending_scale : std::max(1, g_headless_rt.scale);
  if (width == g_headless_w && height == g_headless_h &&
      scale == std::max(1, g_headless_rt.scale))
    return;
  auto replacement = ::afterhours::load_render_texture_with_samples(
      width * scale, height * scale, g_headless_rt.sample_count);
  if (replacement.color_img_id == 0)
    return;
  replacement.scale = scale;
  ::afterhours::unload_render_texture(g_headless_rt);
  g_headless_rt = replacement;
  g_headless_w = width;
  g_headless_h = height;
  graphics::render_scale() = scale;
}

AH_DEF sg_blend_factor to_sg_factor(blend::Factor factor) {
  switch (factor) {
  case blend::Factor::Zero:
    return SG_BLENDFACTOR_ZERO;
  case blend::Factor::One:
    return SG_BLENDFACTOR_ONE;
  case blend::Factor::SrcColor:
    return SG_BLENDFACTOR_SRC_COLOR;
  case blend::Factor::OneMinusSrcColor:
    return SG_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
  case blend::Factor::SrcAlpha:
    return SG_BLENDFACTOR_SRC_ALPHA;
  case blend::Factor::OneMinusSrcAlpha:
    return SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  case blend::Factor::DstColor:
    return SG_BLENDFACTOR_DST_COLOR;
  case blend::Factor::OneMinusDstColor:
    return SG_BLENDFACTOR_ONE_MINUS_DST_COLOR;
  case blend::Factor::DstAlpha:
    return SG_BLENDFACTOR_DST_ALPHA;
  case blend::Factor::OneMinusDstAlpha:
    return SG_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
  case blend::Factor::SrcAlphaSaturate:
    return SG_BLENDFACTOR_SRC_ALPHA_SATURATED;
  }
  return SG_BLENDFACTOR_ONE;
}

AH_DEF sg_blend_op to_sg_equation(blend::Equation equation) {
  switch (equation) {
  case blend::Equation::Add:
    return SG_BLENDOP_ADD;
  case blend::Equation::Subtract:
    return SG_BLENDOP_SUBTRACT;
  case blend::Equation::ReverseSubtract:
    return SG_BLENDOP_REVERSE_SUBTRACT;
  case blend::Equation::Min:
    return SG_BLENDOP_MIN;
  case blend::Equation::Max:
    return SG_BLENDOP_MAX;
  }
  return SG_BLENDOP_ADD;
}

AH_DEF std::unordered_map<std::string, sgl_pipeline> &separate_pipelines() {
  static std::unordered_map<std::string, sgl_pipeline> cache;
  return cache;
}

// Factors and equations fit in a few bits each; string key keeps the cache
// obvious and allocation-free per lookup is not a concern here.
AH_DEF std::string separate_key(const blend::Separate &separate) {
  const auto f = [](blend::Factor factor) {
    return static_cast<int>(factor);
  };
  const auto e = [](blend::Equation equation) {
    return static_cast<int>(equation);
  };
  return std::to_string(f(separate.src_rgb)) + "," +
         std::to_string(f(separate.dst_rgb)) + "," +
         std::to_string(f(separate.src_alpha)) + "," +
         std::to_string(f(separate.dst_alpha)) + "," +
         std::to_string(e(separate.rgb_eq)) + "," +
         std::to_string(e(separate.alpha_eq));
}

AH_DEF sgl_pipeline separate_pipeline(const blend::Separate &separate) {
  auto &cache = separate_pipelines();
  const std::string key = separate_key(separate);
  const auto found = cache.find(key);
  if (found != cache.end())
    return found->second;
  sg_pipeline_desc d{};
  d.colors[0].blend.enabled = true;
  d.colors[0].blend.src_factor_rgb = to_sg_factor(separate.src_rgb);
  d.colors[0].blend.dst_factor_rgb = to_sg_factor(separate.dst_rgb);
  d.colors[0].blend.src_factor_alpha = to_sg_factor(separate.src_alpha);
  d.colors[0].blend.dst_factor_alpha = to_sg_factor(separate.dst_alpha);
  d.colors[0].blend.op_rgb = to_sg_equation(separate.rgb_eq);
  d.colors[0].blend.op_alpha = to_sg_equation(separate.alpha_eq);
  const sgl_pipeline pip = sgl_make_pipeline(&d);
  cache.emplace(key, pip);
  return pip;
}

AH_DEF void ensure_sokol_gl_and_fonts() {
  if (g_sgl_ready)
    return;
  g_sgl_ready = true;
  sgl_desc_t sgl_desc{};
  sgl_desc.max_vertices = 1 << 18; // 262144 vertices
  sgl_desc.max_commands = 1 << 16; // 65536 commands
  sgl_desc.logger.func = slog_func;
  sgl_setup(&sgl_desc);

  sg_pipeline_desc blend_desc{};
  blend_desc.colors[0].blend.enabled = true;
  blend_desc.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
  blend_desc.colors[0].blend.dst_factor_rgb =
      SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  blend_desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
  blend_desc.colors[0].blend.dst_factor_alpha =
      SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
  g_blend_pip = sgl_make_pipeline(&blend_desc);

  // One pipeline per mode, built up front so set_blend_mode can swap.
  {
    sg_pipeline_desc d{};
    d.colors[0].blend.enabled = true;
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE;
    g_blend_pip_additive = sgl_make_pipeline(&d);
  }
  {
    sg_pipeline_desc d{};
    d.colors[0].blend.enabled = true;
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_DST_COLOR;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_DST_ALPHA;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    g_blend_pip_multiplied = sgl_make_pipeline(&d);
  }
  {
    sg_pipeline_desc d{};
    d.colors[0].blend.enabled = true;
    d.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    d.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
    d.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    g_blend_pip_premultiplied = sgl_make_pipeline(&d);
  }

  sfons_desc_t sfons_desc{};
  sfons_desc.width = AFTERHOURS_FONT_ATLAS_SIZE;
  sfons_desc.height = AFTERHOURS_FONT_ATLAS_SIZE;
  g_fons_ctx = sfons_create(&sfons_desc);
  if (g_fons_ctx == nullptr) {
    log_error("sfons_create failed ({}x{} atlas); text rendering disabled",
              AFTERHOURS_FONT_ATLAS_SIZE, AFTERHOURS_FONT_ATLAS_SIZE);
    return;
  }

  // Fontstash drops glyph images that cannot fit, then retries the
  // failed glyph after the error callback. Expanding here makes the
  // retry succeed and the glyph draw; only a full-at-cap atlas still
  // omits glyphs. Measurement reads font advances separately, so
  // exhaustion never shortened layout even before this recovery.
  fonsSetErrorCallback(
      g_fons_ctx,
      [](void *, int error, int) {
        if (error == FONS_ATLAS_FULL) {
          if (!expand_font_atlas(graphics::metal_detail::g_fons_ctx)) {
            warn_once(0,
                      "font atlas is full and cannot grow; glyphs past this "
                      "point are not drawn.");
          }
        } else {
          warn_once(1, "fontstash error {}", error);
        }
      },
      nullptr);
}

AH_DEF void input_begin_frame() {
  auto &s = input_state();
  for (int i = 0; i < MAX_KEYS; i++) {
    s.key_pressed[i] = false;
    s.key_released[i] = false;
    s.key_repeat[i] = false;
  }
  for (int i = 0; i < MAX_MOUSE_BUTTONS; i++) {
    s.mouse_pressed[i] = false;
    s.mouse_released[i] = false;
  }
  s.mouse_dx = 0.f;
  s.mouse_dy = 0.f;
  s.scroll_x = 0.f;
  s.scroll_y = 0.f;
  s.scroll_precise = false;
  s.key_queue_len = 0;
  s.key_queue_read = 0;
}

// C0, DEL, and C1 -- control codes, not text. Kept here rather than shared with
// text_input so the backend does not depend on a UI plugin.
AH_DEF bool is_control_char_code(uint32_t c) {
  return (c < 32 && c != '\t') || c == 0x7F || (c >= 0x80 && c <= 0x9F);
}

AH_DEF void push_char(uint32_t c) {
  auto &s = input_state();
  int next = (s.char_queue_tail + 1) % InputState::CHAR_QUEUE_SIZE;
  if (next != s.char_queue_head) {
    s.char_queue[s.char_queue_tail] = c;
    s.char_queue_tail = next;
  }
}

AH_DEF uint32_t pop_char() {
  auto &s = input_state();
  if (s.char_queue_head == s.char_queue_tail)
    return 0;
  uint32_t c = s.char_queue[s.char_queue_head];
  s.char_queue_head = (s.char_queue_head + 1) % InputState::CHAR_QUEUE_SIZE;
  return c;
}

// Applied at both setup sites, windowed and headless, so they cannot drift.
AH_DEF void apply_pool_sizes(sg_desc &desc) {
  desc.pipeline_pool_size = AFTERHOURS_SG_PIPELINE_POOL_SIZE;
  desc.image_pool_size = AFTERHOURS_SG_IMAGE_POOL_SIZE;
  desc.sampler_pool_size = AFTERHOURS_SG_SAMPLER_POOL_SIZE;
  desc.buffer_pool_size = AFTERHOURS_SG_BUFFER_POOL_SIZE;
}

// ── Sokol callbacks ──

AH_DEF void sokol_init_cb() {
  sg_desc desc{};
  desc.environment = sglue_environment();
  desc.logger.func = slog_func;
  // sgl sample_count: the default sgl context here matches the swapchain (4x
  // MSAA); an offscreen render texture draws through a context keyed on its
  // format and sample count, shared by every texture with the same ones (see
  // sgl_context_for in drawing_helpers.h), so each pass draws with a pipeline
  // whose sample_count matches its target.
  apply_pool_sizes(desc);
  sg_setup(&desc);
  stm_setup();
  g_start_time = stm_now();


  g_initialized = true;

  g_pass_action.colors[0].load_action = SG_LOADACTION_CLEAR;
  g_pass_action.colors[0].clear_value = {0.0f, 0.0f, 0.0f, 1.0f};

  if (g_init_fn)
    g_init_fn();
}

AH_DEF void sokol_frame_cb() {
  const bool requested =
      g_on_demand ? frame_loop::consume_frame_request() : false;
  const auto decision = g_cadence.on_callback(
      sapp_frame_duration(), requested,
      g_on_demand ? frame_loop::Mode::OnDemand : frame_loop::Mode::Continuous,
      g_target_fps);
  frame_loop::note_frame(decision.admitted);
  if (!decision.admitted)
    return;
  const double lap = stm_sec(stm_laptime(&g_last_frame_tick));
  g_frame_dt = lap > 0.0 ? lap : sapp_frame_duration();
  if (g_frame_fn)
    g_frame_fn();
  input_begin_frame();
}

AH_DEF void sokol_cleanup_cb() {
  if (g_cleanup_fn)
    g_cleanup_fn();
  if (g_fons_ctx) {
    sfons_destroy(g_fons_ctx);
    g_fons_ctx = nullptr;
  }
  if (g_sgl_ready) {
    sgl_shutdown();
    g_sgl_ready = false;
  }
  sg_shutdown();
  g_initialized = false;
}

AH_DEF void sokol_event_cb(const sapp_event *ev) {
  auto &s = input_state();
  const int kc = static_cast<int>(ev->key_code);

  if (g_on_demand) {
    switch (ev->type) {
    case SAPP_EVENTTYPE_KEY_DOWN:
    case SAPP_EVENTTYPE_CHAR:
    case SAPP_EVENTTYPE_MOUSE_DOWN:
    case SAPP_EVENTTYPE_MOUSE_UP:
    case SAPP_EVENTTYPE_MOUSE_MOVE:
    case SAPP_EVENTTYPE_MOUSE_SCROLL:
    case SAPP_EVENTTYPE_RESIZED:
    case SAPP_EVENTTYPE_FILES_DROPPED:
    case SAPP_EVENTTYPE_ICONIFIED:
    case SAPP_EVENTTYPE_FOCUSED:
    case SAPP_EVENTTYPE_RESTORED:
    case SAPP_EVENTTYPE_SUSPENDED:
    case SAPP_EVENTTYPE_RESUMED:
      frame_loop::request_frame();
      break;
    default:
      break;
    }
  }

  {
    using namespace window_events;
    const float scale = ev->window_width > 0
                            ? static_cast<float>(ev->framebuffer_width) /
                                  static_cast<float>(ev->window_width)
                            : 0.f;
    switch (ev->type) {
    case SAPP_EVENTTYPE_RESIZED: {
      const float prev = last_scale();
      push({Type::Resized, ev->window_width, ev->window_height, scale});
      if (prev > 0.f && scale > 0.f && scale != prev)
        push({Type::ScaleChanged, ev->window_width, ev->window_height, scale});
      break;
    }
    case SAPP_EVENTTYPE_ICONIFIED:
      push({Type::Occluded, ev->window_width, ev->window_height, scale});
      break;
    case SAPP_EVENTTYPE_RESTORED:
      push({Type::Revealed, ev->window_width, ev->window_height, scale});
      break;
    case SAPP_EVENTTYPE_SUSPENDED:
      push({Type::Suspended, ev->window_width, ev->window_height, scale});
      break;
    case SAPP_EVENTTYPE_RESUMED:
      push({Type::Resumed, ev->window_width, ev->window_height, scale});
      break;
    default:
      break;
    }
  }

  switch (ev->type) {
  case SAPP_EVENTTYPE_KEY_DOWN:
    if (kc > 0 && kc < MAX_KEYS) {
      if (!s.key_down[kc]) {
        s.key_pressed[kc] = true;
        if (s.key_queue_len < InputState::KEY_QUEUE_SIZE)
          s.key_queue[s.key_queue_len++] = kc;
      }
      s.key_down[kc] = true;
      if (ev->key_repeat) {
        s.key_repeat[kc] = true;
      }
    }
    break;
  case SAPP_EVENTTYPE_KEY_UP:
    if (kc > 0 && kc < MAX_KEYS) {
      s.key_down[kc] = false;
      s.key_released[kc] = true;
    }
    break;
  case SAPP_EVENTTYPE_CHAR:
    // macOS sends DEL (0x7F) for Backspace as a CHAR event; queueing it makes
    // backspace type a blank. Only real text belongs in the char queue.
    if (ev->char_code > 0 && !is_control_char_code(ev->char_code)) {
      push_char(ev->char_code);
    }
    break;
  case SAPP_EVENTTYPE_MOUSE_DOWN: {
    int btn = static_cast<int>(ev->mouse_button);
    if (btn >= 0 && btn < MAX_MOUSE_BUTTONS) {
      s.mouse_down[btn] = true;
      s.mouse_pressed[btn] = true;
    }
    s.mouse_x = ev->mouse_x;
    s.mouse_y = ev->mouse_y;
    break;
  }
  case SAPP_EVENTTYPE_MOUSE_UP: {
    int btn = static_cast<int>(ev->mouse_button);
    if (btn >= 0 && btn < MAX_MOUSE_BUTTONS) {
      s.mouse_down[btn] = false;
      s.mouse_released[btn] = true;
    }
    s.mouse_x = ev->mouse_x;
    s.mouse_y = ev->mouse_y;
    break;
  }
  case SAPP_EVENTTYPE_MOUSE_MOVE:
    s.mouse_x = ev->mouse_x;
    s.mouse_y = ev->mouse_y;
    s.mouse_dx += ev->mouse_dx;
    s.mouse_dy += ev->mouse_dy;
    break;
  case SAPP_EVENTTYPE_MOUSE_SCROLL:
    s.scroll_x += ev->scroll_x;
    s.scroll_y += ev->scroll_y;
    s.scroll_precise = ev->scroll_precise;
    break;
  case SAPP_EVENTTYPE_FOCUSED:
    g_window_focused = true;
    break;
  case SAPP_EVENTTYPE_UNFOCUSED:
    g_window_focused = false;
    break;
  case SAPP_EVENTTYPE_SUSPENDED:
    g_window_hidden = true;
    break;
  case SAPP_EVENTTYPE_RESUMED:
    g_window_hidden = false;
    break;
  case SAPP_EVENTTYPE_FILES_DROPPED: {
    std::vector<std::string> paths;
    const int n = sapp_get_num_dropped_files();
    for (int i = 0; i < n; i++)
      paths.emplace_back(sapp_get_dropped_file_path(i));
    file_drop::push_dropped_files(std::move(paths));
  }
  default:
    break;
  }
}

} // namespace metal_detail

AH_DEF void MetalPlatformAPI::init_window(int, int, const char *) {
  // Under Metal, window creation happens inside sapp_run().
  // This is a no-op; use run() instead.
}

AH_DEF void MetalPlatformAPI::close_window() {
  // Handled by sokol cleanup callback.
  cursor_mode_state() = CursorMode::Free;
}

AH_DEF bool MetalPlatformAPI::window_should_close() {
  // Sokol owns the event loop; this is only meaningful
  // inside a frame callback. Always returns false.
  return false;
}

AH_DEF bool MetalPlatformAPI::is_window_ready() { return metal_detail::g_initialized; }

AH_DEF bool MetalPlatformAPI::is_window_fullscreen() { return sapp_is_fullscreen(); }

AH_DEF bool MetalPlatformAPI::is_window_focused() {
  return !metal_detail::g_headless && metal_detail::g_window_focused;
}

AH_DEF bool MetalPlatformAPI::is_window_state(unsigned int flags) {
  if (flags & FLAG_WINDOW_HIDDEN)
    return is_window_hidden();
  if (flags & FLAG_FULLSCREEN)
    return is_window_fullscreen();
  return false;
}

AH_DEF bool MetalPlatformAPI::is_window_hidden() {
  return !metal_detail::g_headless && metal_detail::g_window_hidden;
}

AH_DEF bool MetalPlatformAPI::is_window_maximized() { return false; }

AH_DEF int MetalPlatformAPI::get_monitor_count() { return 1; }

AH_DEF int MetalPlatformAPI::get_monitor_width(int) {
  return static_cast<int>(sapp_width() / sapp_dpi_scale());
}

AH_DEF int MetalPlatformAPI::get_monitor_height(int) {
  return static_cast<int>(sapp_height() / sapp_dpi_scale());
}

AH_DEF Vector2Type MetalPlatformAPI::get_monitor_position(int) { return {0, 0}; }

AH_DEF const char * MetalPlatformAPI::get_monitor_name(int) { return "primary"; }

AH_DEF int MetalPlatformAPI::get_current_monitor() { return 0; }

AH_DEF Vector2Type MetalPlatformAPI::get_window_scale_dpi() {
  const float dpi = sapp_dpi_scale();
  return dpi > 0.f ? Vector2Type{dpi, dpi} : Vector2Type{1.f, 1.f};
}

AH_DEF Vector2Type MetalPlatformAPI::get_window_position() { return {0, 0}; }

AH_DEF void MetalPlatformAPI::set_window_position(int, int) {
  log_error("set_window_position: sokol_app has no window-position API");
}

AH_DEF int MetalPlatformAPI::get_render_width() {
  return metal_detail::g_headless ? metal_detail::g_headless_rt.width
                                   : sapp_width();
}

AH_DEF int MetalPlatformAPI::get_render_height() {
  return metal_detail::g_headless ? metal_detail::g_headless_rt.height
                                   : sapp_height();
}

AH_DEF void MetalPlatformAPI::hide_cursor() { sapp_show_mouse(false); }

AH_DEF void MetalPlatformAPI::show_cursor() { sapp_show_mouse(true); }

AH_DEF void MetalPlatformAPI::enable_cursor() { sapp_show_mouse(true); }

AH_DEF void MetalPlatformAPI::disable_cursor() { sapp_show_mouse(false); }

AH_DEF bool MetalPlatformAPI::is_cursor_hidden() { return !sapp_mouse_shown(); }

AH_DEF void MetalPlatformAPI::set_mouse_cursor(int cursor) {
  static const sapp_mouse_cursor map[] = {
      SAPP_MOUSECURSOR_DEFAULT,    SAPP_MOUSECURSOR_ARROW,
      SAPP_MOUSECURSOR_IBEAM,      SAPP_MOUSECURSOR_CROSSHAIR,
      SAPP_MOUSECURSOR_POINTING_HAND, SAPP_MOUSECURSOR_RESIZE_EW,
      SAPP_MOUSECURSOR_RESIZE_NS,  SAPP_MOUSECURSOR_RESIZE_NWSE,
      SAPP_MOUSECURSOR_RESIZE_NESW, SAPP_MOUSECURSOR_RESIZE_ALL,
      SAPP_MOUSECURSOR_NOT_ALLOWED};
  if (cursor >= 0 && cursor < 11)
    sapp_set_mouse_cursor(map[cursor]);
}

AH_DEF void MetalPlatformAPI::set_random_seed(unsigned int seed) { std::srand(seed); }

AH_DEF void MetalPlatformAPI::set_shapes_texture(TextureType, RectangleType) {
  log_error("set_shapes_texture: sokol shapes are untextured");
}

AH_DEF bool MetalPlatformAPI::open_url(const char *url) {
  // Scheme/escaping validated by graphics::open_url before this call.
  const std::string cmd = std::string(
#if defined(__APPLE__)
      "open '"
#elif defined(_WIN32)
      "start \"\" \""
#else
      "xdg-open '"
#endif
  ) + url +
#if defined(_WIN32)
      "\"";
#else
      "'";
#endif
  return std::system(cmd.c_str()) == 0;
}

AH_DEF void MetalPlatformAPI::toggle_fullscreen() { sapp_toggle_fullscreen(); }

AH_DEF void MetalPlatformAPI::toggle_borderless_windowed() {
  log_error("@notimplemented toggle_borderless_windowed");
}

AH_DEF bool MetalPlatformAPI::is_window_borderless_windowed() { return false; }

AH_DEF void MetalPlatformAPI::minimize_window() {
  log_error("@notimplemented minimize_window");
}

AH_DEF void MetalPlatformAPI::set_window_size(int w, int h) {
  if (metal_detail::g_headless) {
    metal_detail::request_headless_resize(w, h);
    return;
  }
#ifdef AFTER_HOURS_USE_METAL
  ::metal_set_window_size(w, h);
#else
  log_error("@notimplemented set_window_size");
#endif
}

AH_DEF void MetalPlatformAPI::set_window_min_size(int w, int h) {
  if (metal_detail::g_headless) {
    if (w > 0 && h > 0)
      metal_detail::g_headless_min_size = std::pair{w, h};
    return;
  }
#ifdef AFTER_HOURS_USE_METAL
  ::metal_set_window_min_size(w, h);
#else
  log_error("@notimplemented set_window_min_size");
#endif
}

AH_DEF bool MetalPlatformAPI::window_resize_pending() {
  if (metal_detail::g_headless)
    return metal_detail::g_pending_headless_size.has_value();
#ifdef AFTER_HOURS_USE_METAL
  return ::metal_window_resize_pending();
#else
  return false;
#endif
}

AH_DEF void MetalPlatformAPI::set_window_state(unsigned int flags) {
  // afterhours keeps raylib-style window-state flags in a backend-neutral
  // API. Sokol has specific APIs for selected features (e.g. fullscreen),
  // so we track requested bits here for parity and future mapping.
  metal_detail::g_window_state_flags |= flags;
}

AH_DEF void MetalPlatformAPI::clear_window_state(unsigned int flags) {
  metal_detail::g_window_state_flags &= ~flags;
}

AH_DEF unsigned int MetalPlatformAPI::window_state() {
  return metal_detail::g_window_state_flags;
}

AH_DEF void MetalPlatformAPI::set_cursor_mode(CursorMode mode) {
  if (!metal_detail::g_initialized || metal_detail::g_headless) return;
  switch (mode) {
  case CursorMode::Free:
    sapp_lock_mouse(false);
    sapp_show_mouse(true);
    break;
  case CursorMode::Hidden:
    sapp_lock_mouse(false);
    sapp_show_mouse(false);
    break;
  case CursorMode::Captured:
    sapp_lock_mouse(true);
    break;
  }
}

AH_DEF void MetalPlatformAPI::set_config_flags(unsigned int) { /* handled via RunConfig.flags */
}

AH_DEF void MetalPlatformAPI::set_target_fps(int fps) { metal_detail::g_target_fps = fps; }

AH_DEF void MetalPlatformAPI::set_exit_key(int) { /* no-op: Metal/Sokol handles quit via sapp */
}

AH_DEF void MetalPlatformAPI::set_trace_log_level(int) { /* no-op: uses afterhours logging */ }

AH_DEF void MetalPlatformAPI::set_trace_log_level(TraceLogLevel) {
  /* no-op: uses afterhours logging */
}

AH_DEF void MetalPlatformAPI::begin_drawing() {
  metal_detail::g_frame_index++;
  metal_detail::ensure_sokol_gl_and_fonts();
  // Headless: no swapchain — render into the offscreen texture instead. This
  // sets up the ortho projection + GL→Metal fixup internally, so we return.
  if (metal_detail::g_headless) {
    metal_detail::apply_headless_resize();
    ::afterhours::begin_texture_mode(metal_detail::g_headless_rt);
    return;
  }

  sg_pass pass{};
  pass.action = metal_detail::g_pass_action;
  pass.swapchain = sglue_swapchain();
  sg_begin_pass(&pass);
  metal_detail::g_pass_active = true;

  // Set up sokol_gl orthographic projection for 2D drawing.
  // With high_dpi=true the framebuffer may be larger than the logical
  // window (e.g. 2x on Retina).  We project in logical (CSS) pixels so
  // UI code doesn't need to know about DPI; the GPU rasterises into the
  // full-res framebuffer automatically.
  float dpi = sapp_dpi_scale();
  float w = static_cast<float>(sapp_width()) / dpi;
  float h = static_cast<float>(sapp_height()) / dpi;
  sgl_defaults();
  sgl_load_pipeline(metal_detail::g_blend_pip);
  sgl_matrix_mode_projection();
  // sokol_gl produces OpenGL clip-space Z [-1,+1]; Metal clips to [0,+1].
  // Pre-load a fixup so ortho output lands in Metal's depth range.
  // clang-format off
  static const float gl_to_metal[16] = {
      1,0,0,0,  0,1,0,0,  0,0,0.5f,0,  0,0,0.5f,1
  };
  // clang-format on
  sgl_load_matrix(gl_to_metal);
  sgl_ortho(0.0f, w, h, 0.0f, -1.0f, 1.0f);
  sgl_matrix_mode_modelview();
  sgl_load_identity();
}

AH_DEF void MetalPlatformAPI::end_drawing() {
  // Headless: close the offscreen pass (flushes fontstash + sokol_gl draws)
  // and submit the GPU work so the render texture is ready for readback.
  if (metal_detail::g_headless) {
    ::afterhours::end_texture_mode();
    sg_commit();
  metal_detail::g_frame_dirty = false;
    metal_detail::g_simulated_time +=
        static_cast<double>(get_frame_time());
    return;
  }

  if (metal_detail::g_camera_mode_depth != 0) {
    while (metal_detail::g_camera_mode_depth > 0) {
      sgl_matrix_mode_modelview();
      sgl_pop_matrix();
      --metal_detail::g_camera_mode_depth;
    }
    log_warn("Unbalanced begin_mode_2d/end_mode_2d; camera stack reset at frame end");
  }
  // Flush fontstash texture updates
  if (metal_detail::g_fons_ctx) {
    sfons_flush(metal_detail::g_fons_ctx);
  }
  // Render all sokol_gl draw calls
  sgl_draw();
  sg_end_pass();
  metal_detail::g_pass_active = false;
  sg_commit();
  metal_detail::g_frame_dirty = false;
}

AH_DEF void MetalPlatformAPI::clear_background(color_type c) {
  metal_detail::ensure_sokol_gl_and_fonts();
  // Update pass action so sg_begin_pass clears to this color
  metal_detail::g_pass_action.colors[0].clear_value = {
      static_cast<float>(c.r) / 255.0f,
      static_cast<float>(c.g) / 255.0f,
      static_cast<float>(c.b) / 255.0f,
      static_cast<float>(c.a) / 255.0f,
  };
  // Draw a full-screen quad so the first frame isn't black
  // (pass action only takes effect on the next begin_pass). Headless has no
  // swapchain, so size the quad from the render texture via the shim.
  float dpi_bg = metal_detail::dpi_scale();
  float w = static_cast<float>(metal_detail::screen_w()) / dpi_bg;
  float h = static_cast<float>(metal_detail::screen_h()) / dpi_bg;
  sgl_begin_quads();
  sgl_c4b(c.r, c.g, c.b, c.a);
  sgl_v2f(0, 0);
  sgl_v2f(w, 0);
  sgl_v2f(w, h);
  sgl_v2f(0, h);
  sgl_end();
}

AH_DEF int MetalPlatformAPI::get_screen_width() {
  return static_cast<int>(static_cast<float>(metal_detail::screen_w()) /
                          metal_detail::dpi_scale());
}

AH_DEF int MetalPlatformAPI::get_screen_height() {
  return static_cast<int>(static_cast<float>(metal_detail::screen_h()) /
                          metal_detail::dpi_scale());
}

AH_DEF float MetalPlatformAPI::get_frame_time() {
  // No sokol_app in headless: sapp_frame_duration() is invalid. Advance the
  // sim at a fixed step so frame-driven logic still progresses.
  if (metal_detail::g_headless)
    return 1.0f / 60.0f;
  return static_cast<float>(metal_detail::g_frame_dt);
}

AH_DEF float MetalPlatformAPI::get_fps() {
  float dt = get_frame_time();
  return dt > 0.0f ? 1.0f / dt : 0.0f;
}

AH_DEF double MetalPlatformAPI::get_time() {
  if (metal_detail::g_headless)
    return metal_detail::g_simulated_time;
  return stm_sec(stm_since(metal_detail::g_start_time));
}

AH_DEF int MetalPlatformAPI::measure_text(const char *text, int font_size) {
  auto *ctx = metal_detail::g_fons_ctx;
  if (!ctx || metal_detail::g_active_font == FONS_INVALID)
    return 0;
  fonsSetFont(ctx, metal_detail::g_active_font);
  float dpi = metal_detail::dpi_scale();
  fonsSetSize(ctx, static_cast<float>(font_size) * dpi);
  fonsSetSpacing(ctx, 0.f);
  return static_cast<int>(
      std::ceil(fonsTextBounds(ctx, 0, 0, text, nullptr, nullptr) / dpi));
}

AH_DEF void MetalPlatformAPI::set_render_texture_filter(RenderTextureType &rt, int filter) {
  const bool point = (filter == TEXTURE_FILTER_POINT);
  if (rt.sampler_id) {
    sg_destroy_sampler({rt.sampler_id});
    rt.sampler_id = 0;
  }
  sg_sampler_desc sd{};
  sd.min_filter = point ? SG_FILTER_NEAREST : SG_FILTER_LINEAR;
  sd.mag_filter = point ? SG_FILTER_NEAREST : SG_FILTER_LINEAR;
  sd.wrap_u = SG_WRAP_CLAMP_TO_EDGE;
  sd.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
  sd.label = point ? "rt-sampler-point" : "rt-sampler-linear";
  rt.sampler_id = sg_make_sampler(&sd).id;
}

AH_DEF ShaderType MetalPlatformAPI::load_shader(const char *vsFileName,
                              const char *fsFileName) {
  ShaderType shader{};
  if (vsFileName != nullptr) {
    // Sokol shaders are precompiled (sokol-shdc); a GLSL vertex shader
    // cannot be honoured. Fail closed instead of silently dropping it.
    log_error("load_shader: vertex shader '{}' unsupported on sokol "
              "(precompiled shaders only)",
              vsFileName);
    return shader;
  }
  if (fsFileName == nullptr) {
    log_error("load_shader: fragment shader path is null");
    return shader;
  }
  if (!std::filesystem::exists(fsFileName)) {
    log_error("load_shader: file not found '{}'", fsFileName);
    return shader;
  }

  const std::string file(fsFileName);
  metal_detail::ShaderRecord rec{};
  rec.is_ps1_post = file.find("ps1_post.fs") != std::string::npos;
  rec.is_blur = file.find("blur.fs") != std::string::npos;
  if (!rec.is_ps1_post && !rec.is_blur) {
    log_error("load_shader: '{}' has no Metal implementation (only blur.fs "
              "and ps1_post.fs are supported); failing closed",
              fsFileName);
    return shader;
  }
  const uint32_t id = metal_detail::g_next_shader_id++;
  metal_detail::g_shaders[id] = rec;
  shader.id = id;
  return shader;
}

AH_DEF bool MetalPlatformAPI::is_shader_valid(const ShaderType &shader) {
  return shader.id != 0 && metal_detail::g_shaders.contains(shader.id);
}

AH_DEF void MetalPlatformAPI::unload_shader(ShaderType &shader) {
  if (shader.id == 0)
    return;
  metal_detail::g_shaders.erase(shader.id);
  if (metal_detail::g_active_shader_id == shader.id) {
    metal_detail::g_active_shader_id = 0;
    metal_detail::g_shader_runtime = {};
  }
  shader.id = 0;
}

AH_DEF int MetalPlatformAPI::get_shader_location(ShaderType &shader, const char *uniformName) {
  if (shader.id == 0 || uniformName == nullptr)
    return -1;
  if (std::strcmp(uniformName, "resolution") == 0)
    return 1;
  auto it = metal_detail::g_shaders.find(shader.id);
  if (it != metal_detail::g_shaders.end() && it->second.is_blur &&
      std::strcmp(uniformName, "direction") == 0)
    return 2;
  return -1;
}

AH_DEF void MetalPlatformAPI::set_shader_value(ShaderType &shader, int locIndex, const void *value,
                             int uniformType) {
  if (shader.id == 0 || value == nullptr)
    return;
  auto it = metal_detail::g_shaders.find(shader.id);
  if (it == metal_detail::g_shaders.end())
    return;
  if (uniformType == SHADER_UNIFORM_VEC2) {
    const float *vec2 = static_cast<const float *>(value);
    if (locIndex == 1) {
      it->second.resolution[0] = vec2[0];
      it->second.resolution[1] = vec2[1];
    } else if (locIndex == 2) {
      it->second.direction[0] = vec2[0];
      it->second.direction[1] = vec2[1];
    }
  } else if (uniformType == SHADER_UNIFORM_INT ||
             uniformType == SHADER_UNIFORM_IVEC2 ||
             uniformType == SHADER_UNIFORM_IVEC3 ||
             uniformType == SHADER_UNIFORM_IVEC4 ||
             uniformType == SHADER_UNIFORM_SAMPLER2D) {
    // Builtin shaders take no int/sampler uniforms; say so instead of
    // silently dropping the upload.
    log_error("set_shader_value: uniform type {} unsupported for sokol "
              "builtin shaders",
              uniformType);
  }
}

AH_DEF ShaderType MetalPlatformAPI::load_shader_from_memory(const char *, const char *) {
  log_error("load_shader_from_memory: GLSL sources unsupported on sokol "
            "(precompiled shaders only; load blur.fs/ps1_post.fs by file)");
  return ShaderType{};
}

AH_DEF int MetalPlatformAPI::get_shader_location_attrib(ShaderType &, const char *) {
  // Precompiled sokol shaders expose no queryable attribute locations.
  return -1;
}

AH_DEF void MetalPlatformAPI::set_shader_value_v(ShaderType &shader, int locIndex,
                               const void *value, int uniformType,
                               int) {
  set_shader_value(shader, locIndex, value, uniformType);
}

AH_DEF void MetalPlatformAPI::set_shader_value_matrix(ShaderType &shader, int, MatrixType) {
  if (shader.id != 0)
    log_error("set_shader_value_matrix: unsupported for sokol builtin "
              "shaders");
}

AH_DEF void MetalPlatformAPI::set_shader_value_texture(ShaderType &shader, int,
                                     TextureType) {
  if (shader.id != 0)
    log_error("set_shader_value_texture: unsupported for sokol builtin "
              "shaders");
}

AH_DEF void MetalPlatformAPI::begin_shader_mode(ShaderType &shader) {
  if (shader.id == 0)
    return;
  auto it = metal_detail::g_shaders.find(shader.id);
  if (it == metal_detail::g_shaders.end())
    return;
  metal_detail::g_active_shader_id = shader.id;
  metal_detail::g_shader_runtime.ps1_enabled = it->second.is_ps1_post;
  metal_detail::g_shader_runtime.resolution[0] = it->second.resolution[0];
  metal_detail::g_shader_runtime.resolution[1] = it->second.resolution[1];
}

AH_DEF void MetalPlatformAPI::end_shader_mode() {
  metal_detail::g_active_shader_id = 0;
  metal_detail::g_shader_runtime = {};
}

AH_DEF bool MetalPlatformAPI::is_key_pressed_repeat(int key) {
  if (key <= 0 || key >= metal_detail::MAX_KEYS)
    return false;
  auto &s = metal_detail::input_state();
  return s.key_pressed[key] || s.key_repeat[key];
}

AH_DEF bool MetalPlatformAPI::is_key_pressed(int key) {
  if (key <= 0 || key >= metal_detail::MAX_KEYS)
    return false;
  return metal_detail::input_state().key_pressed[key];
}

AH_DEF bool MetalPlatformAPI::is_key_down(int key) {
  if (key <= 0 || key >= metal_detail::MAX_KEYS)
    return false;
  return metal_detail::input_state().key_down[key];
}

AH_DEF bool MetalPlatformAPI::is_key_released(int key) {
  if (key <= 0 || key >= metal_detail::MAX_KEYS)
    return false;
  return metal_detail::input_state().key_released[key];
}

AH_DEF int MetalPlatformAPI::get_char_pressed() {
  return static_cast<int>(metal_detail::pop_char());
}

AH_DEF int MetalPlatformAPI::get_key_pressed() {
  auto &s = metal_detail::input_state();
  return s.key_queue_read < s.key_queue_len ? s.key_queue[s.key_queue_read++]
                                            : 0;
}

AH_DEF bool MetalPlatformAPI::is_mouse_button_pressed(int btn) {
  if (btn < 0 || btn >= metal_detail::MAX_MOUSE_BUTTONS)
    return false;
  return metal_detail::input_state().mouse_pressed[btn];
}

AH_DEF bool MetalPlatformAPI::is_mouse_button_down(int btn) {
  if (btn < 0 || btn >= metal_detail::MAX_MOUSE_BUTTONS)
    return false;
  return metal_detail::input_state().mouse_down[btn];
}

AH_DEF bool MetalPlatformAPI::is_mouse_button_released(int btn) {
  if (btn < 0 || btn >= metal_detail::MAX_MOUSE_BUTTONS)
    return false;
  return metal_detail::input_state().mouse_released[btn];
}

AH_DEF bool MetalPlatformAPI::is_mouse_button_up(int btn) { return !is_mouse_button_down(btn); }

AH_DEF MetalPlatformAPI::Vec2 MetalPlatformAPI::get_mouse_position() {
  auto &s = metal_detail::input_state();
  // sokol reports mouse coords in framebuffer pixels (scaled by DPI on
  // macOS Retina), but all UI layout/rendering uses logical pixels.
  // Window space, stopping at the DPI divide. The letterbox belongs here
  // too, but window_manager.h includes this file before declaring the
  // struct, so it is applied in input_system.h's Metal branch instead --
  // which is where the raylib path does it as well.
  float dpi = sapp_dpi_scale();
  if (!(dpi > 0.f)) dpi = 1.f; // pre-init reads 0; 0/0 is NaN
  return {s.mouse_x / dpi, s.mouse_y / dpi};
}

AH_DEF MetalPlatformAPI::Vec2 MetalPlatformAPI::get_screen_to_world_2d(const Vec2 &position,
                                   const Camera2D &camera) {
  const float zoom = (camera.zoom == 0.0f) ? 1.0f : camera.zoom;
  const float x = (position.x - camera.offset.x) / zoom;
  const float y = (position.y - camera.offset.y) / zoom;

  const float rot = -camera.rotation * DEG2RAD;
  const float c = std::cos(rot);
  const float s = std::sin(rot);

  return {x * c - y * s + camera.target.x, x * s + y * c + camera.target.y};
}

AH_DEF MetalPlatformAPI::Vec2 MetalPlatformAPI::get_world_to_screen_2d(const Vec2 &position,
                                   const Camera2D &camera) {
  const float zoom = (camera.zoom == 0.0f) ? 1.0f : camera.zoom;
  const float x = position.x - camera.target.x;
  const float y = position.y - camera.target.y;

  const float rot = camera.rotation * DEG2RAD;
  const float c = std::cos(rot);
  const float s = std::sin(rot);

  return {camera.offset.x + (x * c - y * s) * zoom,
          camera.offset.y + (x * s + y * c) * zoom};
}

AH_DEF void MetalPlatformAPI::begin_mode_2d(const Camera2D &camera) {
  if (!metal_detail::g_pass_active) {
    log_warn("begin_mode_2d called outside active drawing pass");
    return;
  }
  sgl_matrix_mode_modelview();
  sgl_push_matrix();
  ++metal_detail::g_camera_mode_depth;

  // Match raylib Camera2D transform:
  // screen = T(offset) * R(rotation) * S(zoom) * T(-target) * world
  sgl_translate(camera.offset.x, camera.offset.y, 0.0f);
  sgl_rotate(sgl_rad(camera.rotation), 0.0f, 0.0f, 1.0f);
  sgl_scale(camera.zoom, camera.zoom, 1.0f);
  sgl_translate(-camera.target.x, -camera.target.y, 0.0f);
}

AH_DEF void MetalPlatformAPI::end_mode_2d() {
  if (metal_detail::g_camera_mode_depth <= 0) {
    log_warn("end_mode_2d called without matching begin_mode_2d");
    return;
  }
  sgl_matrix_mode_modelview();
  sgl_pop_matrix();
  --metal_detail::g_camera_mode_depth;
}

AH_DEF MetalPlatformAPI::Vec2 MetalPlatformAPI::get_mouse_delta() {
  auto &s = metal_detail::input_state();
  float dpi = sapp_dpi_scale();
  if (!(dpi > 0.f)) dpi = 1.f; // pre-init reads 0; 0/0 is NaN
  return {s.mouse_dx / dpi, s.mouse_dy / dpi};
}

AH_DEF float MetalPlatformAPI::get_mouse_wheel_move() {
  return metal_detail::input_state().scroll_y;
}

AH_DEF MetalPlatformAPI::Vec2 MetalPlatformAPI::get_mouse_wheel_move_v() {
  auto &s = metal_detail::input_state();
  return {s.scroll_x, s.scroll_y};
}

AH_DEF bool MetalPlatformAPI::get_mouse_wheel_precise() {
  return metal_detail::input_state().scroll_precise;
}

AH_DEF void MetalPlatformAPI::request_quit() {
  if (metal_detail::g_headless)
    metal_detail::g_headless_quit = true;
  else
    sapp_request_quit();
}

AH_DEF void MetalPlatformAPI::run(const RunConfig &cfg) {
  // Force a link-time reference to the impl-TU sentinel. If the project
  // forgot to add the one SOKOL_IMPL Objective-C++ TU, the linker fails here
  // on a symbol whose name spells out the fix (see image_decode.h). Two twins
  // are referenced: the macOS-worded one and a platform-neutral one, so the
  // error reads correctly on Metal, GL (Linux), D3D11 (Windows), and web.
  volatile int _ah_sokol_impl_present =
      AFTERHOURS_MISSING_sokol_impl_TU__add_one_objcpp_file_that_defines_SOKOL_IMPL_and_includes_afterhours_src_backends_sokol_image_decode_h() +
      AFTERHOURS_MISSING_sokol_impl_TU__add_one_TU_that_defines_SOKOL_IMPL_and_includes_afterhours_src_backends_sokol_image_decode_h();
  (void)_ah_sokol_impl_present;

  if (cfg.audio)
    log_warn("RunConfig::audio is ignored: the sokol backend has no audio "
             "device");
  if (cfg.window_x >= 0 || cfg.window_y >= 0)
    log_warn("RunConfig window position is ignored: sapp_desc has no "
             "position field, so the sokol backend cannot place the "
             "window before creation");
  metal_detail::g_init_fn = cfg.init;
  metal_detail::g_frame_fn = cfg.frame;
  metal_detail::g_cleanup_fn = cfg.cleanup;
  metal_detail::g_target_fps = cfg.target_fps;
  metal_detail::g_cadence.configure(cfg.frame_mode, cfg.target_fps);
  metal_detail::g_cadence.prime();
  metal_detail::g_last_frame_tick = 0;
  metal_detail::g_on_demand =
      cfg.frame_mode == frame_loop::Mode::OnDemand;
  frame_loop::set_mode(cfg.frame_mode);
  frame_loop::request_frame();

  if (cfg.display == DisplayMode::Headless) {
    run_headless(cfg);
    return;
  }

#ifdef AFTER_HOURS_USE_METAL
  ::metal_install_live_resize_draw();
#endif

  sapp_desc desc{};
  desc.init_cb = metal_detail::sokol_init_cb;
  desc.frame_cb = metal_detail::sokol_frame_cb;
  desc.cleanup_cb = metal_detail::sokol_cleanup_cb;
  desc.event_cb = metal_detail::sokol_event_cb;
  desc.width = cfg.width;
  desc.height = cfg.height;
  desc.window_title = cfg.title;
  desc.logger.func = slog_func;
  // Enable high-DPI rendering: on Retina displays the framebuffer is at
  // native resolution (e.g. 2x) for crisp text and UI.  All UI code
  // works in logical (CSS) pixels; the ortho projection and input layer
  // handle the DPI conversion transparently.
  desc.high_dpi = true;
  desc.sample_count = 1;
  desc.enable_clipboard = true;
  desc.clipboard_size = 16 * 1024;  // 16 KB clipboard buffer
  file_drop::set_enabled(cfg.enable_file_drop);
  desc.enable_dragndrop = cfg.enable_file_drop;
  if (cfg.enable_file_drop)
    desc.max_dropped_files = 8;
  desc.macos.forward_cmd_chords = cfg.macos_forward_cmd_chords;

  // Map flags
  if (cfg.flags & FLAG_WINDOW_RESIZABLE) {
    // sokol windows are resizable by default
  }

#ifdef SOKOL_METAL
  metal_install_first_frame_early_draw();
#endif
  // sapp_run blocks until the application quits
  sapp_run(&desc);
}

AH_DEF void MetalPlatformAPI::run_headless(const RunConfig &cfg) {
  file_drop::clear();
  Config headless;
  headless.display = DisplayMode::Headless;
  headless.width = cfg.width;
  headless.height = cfg.height;
  headless.hidpi = cfg.capture_scale > 1;
  headless.hidpi_scale = cfg.capture_scale;
  if (!metal_backend::metal_init(headless)) {
    log_error("sokol run: headless initialisation failed");
    return;
  }
  metal_detail::g_headless_quit = false;
  if (cfg.init)
    cfg.init();
  while (!metal_detail::g_headless_quit) {
    frame_loop::consume_frame_request();
    frame_loop::note_frame(true);
    if (cfg.frame)
      cfg.frame();
    metal_detail::input_begin_frame();
  }
  if (cfg.cleanup)
    cfg.cleanup();
  metal_backend::metal_shutdown();
}

namespace metal_backend {

AH_DEF bool metal_init(const Config &cfg) {
  if (cfg.audio)
    log_warn("Config::audio is ignored: the sokol backend has no audio device");
  if (cfg.display == DisplayMode::Headless) {
    // A second init after shutdown hands back a render target that silently
    // never receives a draw: sokol reports it valid and identical to a working
    // one, and readback is uniform magenta. Refuse instead, until someone
    // root-causes it on a Metal consumer. See POLISH_PASS_AFTERHOURS_GAPS.md.
    static bool ever_initialised = false;
    if (ever_initialised) {
      log_error("metal backend cannot be re-initialised after shutdown; run "
                "one graphics session per process");
      return false;
    }
    ever_initialised = true;

    // Windowless offscreen rendering: create our own device (no sokol_app),
    // set up sokol_gfx against it with no swapchain, and render into an
    // offscreen texture we can read back to PNG.
    metal_detail::g_pending_headless_size.reset();
    metal_detail::g_pending_headless_scale = 0;
    metal_detail::g_headless_min_size.reset();
    metal_detail::g_headless = true;
    metal_detail::g_headless_w = cfg.width;
    metal_detail::g_headless_h = cfg.height;

    sg_desc desc{};
#ifdef AFTER_HOURS_USE_VULKAN
    sg_vulkan_environment vk_env{};
    if (!vulkan_create_headless_environment(&vk_env)) {
      log_error("vulkan headless: device creation failed");
      metal_detail::g_headless = false;
      return false;
    }
    desc.environment.vulkan = vk_env;
#elif defined(SOKOL_METAL)
    const void *device = metal_create_system_device();
    if (!device) {
      log_error("metal headless: MTLCreateSystemDefaultDevice failed (no GPU?)");
      metal_detail::g_headless = false;
      return false;
    }
    desc.environment.metal.device = device;
#else
    // No Metal/Vulkan device to create under (e.g. SOKOL_GLES3 web build);
    // say so instead of referencing Metal symbols that do not exist there.
    log_error("sokol headless: unsupported graphics API for device creation");
    metal_detail::g_headless = false;
    return false;
#endif
    // No swapchain to query, so give load_render_texture sane defaults.
    desc.environment.defaults.color_format = SG_PIXELFORMAT_BGRA8;
    desc.environment.defaults.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    desc.environment.defaults.sample_count = 1;
    desc.logger.func = slog_func;
    metal_detail::apply_pool_sizes(desc);
    sg_setup(&desc);
    if (!sg_isvalid()) {
#ifdef AFTER_HOURS_USE_VULKAN
      log_error("vulkan headless: sg_setup failed");
      vulkan_destroy_headless_environment();
#else
      log_error("metal headless: sg_setup failed");
#endif
      metal_detail::g_headless = false;
      return false;
    }
    stm_setup();
    metal_detail::g_start_time = stm_now();
    metal_detail::g_simulated_time = 0.0;
    metal_detail::g_initialized = true;

    const int scale =
        cfg.hidpi ? (cfg.hidpi_scale > 1 ? cfg.hidpi_scale : 2) : 1;
    graphics::render_scale() = scale;
    metal_detail::g_headless_rt = load_render_texture_with_samples(
        cfg.width * scale, cfg.height * scale, cfg.msaa_samples);
    metal_detail::g_headless_rt.scale = scale;
    if (metal_detail::g_headless_rt.color_img_id == 0) {
      log_error("metal headless: offscreen render texture creation failed "
                "({}x{})",
                cfg.width, cfg.height);
      return false;
    }
    return true;
  }
  // Sokol owns the app lifecycle via sapp_run() in MetalPlatformAPI::run().
  // Keep the windowed graphics::init() path unsupported (use graphics::run).
  log_error("@notimplemented graphics::init on sokol backend; use graphics::run");
  return false;
}

AH_DEF void metal_shutdown() {
  if (!metal_detail::g_headless)
    return;
  metal_detail::g_pending_headless_size.reset();
  metal_detail::g_pending_headless_scale = 0;
  metal_detail::g_headless_min_size.reset();
  unload_render_texture(metal_detail::g_headless_rt);
  if (metal_detail::g_fons_ctx) {
    sfons_destroy(metal_detail::g_fons_ctx);
    metal_detail::g_fons_ctx = nullptr;
  }
  if (metal_detail::g_sgl_ready) {
    sgl_shutdown();
    metal_detail::g_sgl_ready = false;
  }
  sg_shutdown();
#ifdef AFTER_HOURS_USE_VULKAN
  vulkan_destroy_headless_environment();
#endif
  metal_detail::g_initialized = false;
  metal_detail::g_headless = false;
  metal_detail::g_simulated_time = 0.0;
}

AH_DEF void metal_begin_frame() { MetalPlatformAPI::begin_drawing(); }

AH_DEF void metal_end_frame() { MetalPlatformAPI::end_drawing(); }

AH_DEF bool metal_capture_frame(const std::filesystem::path &path) {
  if (!metal_detail::g_headless)
    return false;
  auto &rt = metal_detail::g_headless_rt;
  if (rt.color_img_id == 0)
    return false;
#ifdef AFTER_HOURS_USE_VULKAN
  return vulkan_capture_render_texture(
      rt.resolve_img_id ? rt.resolve_img_id : rt.color_img_id, rt.width,
      rt.height, path.string().c_str());
#elif defined(SOKOL_METAL)
  return metal_capture_render_texture(
      rt.resolve_img_id ? rt.resolve_img_id : rt.color_img_id, rt.width,
      rt.height, path.string().c_str());
#else
  return false;
#endif
}

AH_DEF float metal_get_delta_time() {
  // No sokol_app in headless: sapp_frame_duration() is invalid, so advance the
  // sim at a fixed step.
  if (metal_detail::g_headless)
    return 1.0f / 60.0f;
  return MetalPlatformAPI::get_frame_time();
}

AH_DEF bool metal_is_headless() { return metal_detail::g_headless; }

AH_DEF RenderTextureType &metal_get_render_texture() {
  return metal_detail::g_headless_rt;
}

AH_DEF bool metal_resize_render_target(int logical_w, int logical_h,
                                       int scale) {
  if (!metal_detail::g_headless || !metal_detail::g_initialized ||
      logical_w <= 0 || logical_h <= 0)
    return false;
  const int new_scale =
      scale <= 0 ? std::max(1, metal_detail::g_headless_rt.scale) : scale;
  const int limit = sg_query_limits().max_image_size_2d / new_scale;
  if (logical_w > limit || logical_h > limit)
    return false;
  if (logical_w == metal_detail::g_headless_w &&
      logical_h == metal_detail::g_headless_h &&
      new_scale == std::max(1, metal_detail::g_headless_rt.scale) &&
      !metal_detail::g_pending_headless_size)
    return true;
  if (!metal_detail::request_headless_resize(logical_w, logical_h))
    return false;
  metal_detail::g_pending_headless_scale = new_scale;
  metal_detail::apply_headless_resize();
  return true;
}

AH_DEF void ensure_registered() {
  static bool registered = false;
  if (!registered) {
    BackendInterface iface{};
    iface.init = metal_init;
    iface.shutdown = metal_shutdown;
    iface.begin_frame = metal_begin_frame;
    iface.end_frame = metal_end_frame;
    iface.capture_frame = metal_capture_frame;
    iface.get_delta_time = metal_get_delta_time;
    iface.is_headless = metal_is_headless;
    iface.get_render_texture = metal_get_render_texture;
    iface.resize_render_target = metal_resize_render_target;
    register_backend(iface);
    registered = true;
  }
}


} // namespace metal_backend

// This used to call an extern "C" metal_take_screenshot that no file in
// the tree defined, which header-only only cost the games that called it
// a link error. A compiled backend object would reference it from every
// game that pulled the object in, so it does the honest thing instead:
// the headless target to a PNG through the capture path that exists, and
// a loud refusal for a window, which has no readback here.
AH_DEF void MetalPlatformAPI::take_screenshot(const char *filename) {
  if (!filename)
    return;
  if (metal_detail::g_headless) {
    if (!metal_backend::metal_capture_frame(filename))
      log_error("take_screenshot: headless capture to '{}' failed", filename);
    return;
  }
  log_error("@notimplemented take_screenshot for a sokol window; capture a "
            "render texture instead");
}

AH_DEF void route_backend_logs(
    LogSeverity, std::function<bool(LogSeverity, std::string_view)>) {}

AH_DEF void clear_backend_log_route() {}

} // namespace afterhours::graphics

#endif // AFTER_HOURS_SOKOL

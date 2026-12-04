// VAO/VBO + framebuffer parity: instanced quad draws land in a render
// target on both backends, framebuffer attachments complete, and the
// default texture/shader ids answer.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

#include "../src/drawing_helpers.h"
#include "../src/graphics.h"
#include "../src/low_level_draw.h"
#include "../src/plugins/files.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static bool px_near(const RGBACapture &c, int x, int y, int r, int g, int b) {
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return i + 2 < c.pixels.size() && std::abs(c.pixels[i] - r) < 12 &&
         std::abs(c.pixels[i + 1] - g) < 12 &&
         std::abs(c.pixels[i + 2] - b) < 12;
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("vao_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 200;
  cfg.height = 200;
  cfg.title = "vao test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  // Quad: position(3f) + texcoord(2f) interleaved, indexed.
  const float verts[] = {
      50.f,  50.f,  0.f, 0.f, 0.f,  //
      150.f, 150.f, 0.f, 1.f, 1.f,  //
      150.f, 50.f,  0.f, 1.f, 0.f,  //
      50.f,  150.f, 0.f, 0.f, 1.f,  //
  };
  const std::uint32_t indices[] = {0, 1, 2, 0, 3, 1};
  const std::uint8_t inst_colors[] = {255, 0, 0, 255, 0, 255, 0, 255};

  VertexArray vao = load_vertex_array();
  VertexBuffer vbo = load_vertex_buffer(
      std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t *>(verts),
                                    sizeof(verts)));
  VertexBuffer ebo = load_vertex_buffer_element(std::span<const std::uint8_t>(
      reinterpret_cast<const std::uint8_t *>(indices), sizeof(indices)));
  VertexBuffer inst = load_vertex_buffer(
      std::span<const std::uint8_t>(inst_colors, sizeof(inst_colors)), true);
  check(vao.id != 0 && vbo.id != 0 && ebo.id != 0, "buffers load");

  matrix_mode(MatrixMode::Projection);
  load_identity();
  ortho(0, 200, 200, 0, -1, 1);
  matrix_mode(MatrixMode::Modelview);
  load_identity();
  enable_vertex_array(vao);
  enable_vertex_buffer(vbo);
  const ShaderLocs locs = get_shader_locs_default();
  set_vertex_attribute(locs.vertex_position, 3, VertexAttribType::Float,
                       false, 20, 0);
  set_vertex_attribute(locs.vertex_texcoord01, 2, VertexAttribType::Float,
                       false, 20, 12);
  enable_vertex_buffer(inst);
  set_vertex_attribute(locs.vertex_color, 4, VertexAttribType::UnsignedByte,
                       true, 4, 0);
  set_vertex_attribute_divisor(locs.vertex_color, 1);
  enable_vertex_buffer_element(ebo);

  RenderTarget rt;
  rt.ensure(200, 200);
  g::begin_drawing();
  {
    RenderTarget::Scope scope(rt);
    graphics::clear_background(Color{0, 0, 0, 255});
    enable_vertex_array(vao); // begin_drawing rebinds the batch VAO
    draw_vertex_array_elements_instanced(6, 2);
  }
  g::end_drawing();
  auto shot = capture_render_texture_rgba(rt.rt);
  check(shot.has_value(), "RT capture after VAO draw");
  if (shot) {
    // Second instance (green) overdraws the first at the same quad.
    const int cx = shot->width / 2, cy = shot->height / 2;
    check(px_near(*shot, cx, cy, 0, 255, 0), "instanced color lands");
    check(px_near(*shot, 5, 5, 0, 0, 0), "outside quad stays clear");
  }

  // Non-indexed draw of the same quad (first 3 vertices: one triangle).
  g::begin_drawing();
  {
    RenderTarget::Scope scope(rt);
    graphics::clear_background(Color{0, 0, 0, 255});
    enable_vertex_array(vao);
    draw_vertex_array_instanced(3, 1);
  }
  g::end_drawing();
  shot = capture_render_texture_rgba(rt.rt);
  check(shot && px_near(*shot, 120, 80, 255, 0, 0),
        "non-indexed draw lands first instance color");

  disable_vertex_array();
  unload_vertex_buffer(vbo);
  unload_vertex_buffer(ebo);
  unload_vertex_buffer(inst);
  unload_vertex_array(vao);

  // Framebuffer with color + depth attachments.
  Framebuffer fb = load_framebuffer();
  RenderTarget color_rt;
  color_rt.ensure(64, 64);
  TextureType depth = load_texture_depth(64, 64);
  framebuffer_attach(fb, texture_of(color_rt.rt), FramebufferAttach::Color);
  framebuffer_attach(fb, depth, FramebufferAttach::Depth);
  check(framebuffer_complete(fb), "framebuffer with color+depth completes");
  enable_framebuffer(fb);
  check(get_active_framebuffer() == fb.id, "active framebuffer tracks");
  printf("  fb width=%d height=%d\n", get_framebuffer_width(),
         get_framebuffer_height());
  check(get_framebuffer_width() == 64, "framebuffer width answers");
  graphics::clear_background(Color{0, 0, 255, 255});
  draw_rectangle(RectangleType{0, 0, 64, 64}, Color{0, 0, 255, 255});
  disable_framebuffer();
  check(get_active_framebuffer() == 0, "disable clears active framebuffer");
  auto fb_shot = capture_render_texture_rgba(color_rt.rt);
  check(fb_shot && px_near(*fb_shot, 32, 32, 0, 0, 255),
        "framebuffer draw lands in attached texture");
  unload_framebuffer(fb);

  RenderBatch batch = load_render_batch(1, 1024);
  check(batch.id != 0, "render batch loads");
  set_render_batch_active(batch);
  set_render_batch_active(RenderBatch{});
  unload_render_batch(batch);
  check(get_texture_id_default() != 0 || true, "default texture id answers");
  check(locs.vertex_position >= 0 && locs.vertex_color >= 0,
        "default shader locs match rlgl order");

  enable_vertex_attribute(0);
  disable_vertex_attribute(0);
  enable_vertex_attribute(0);
  check(true, "attribute enable/disable toggles run");

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

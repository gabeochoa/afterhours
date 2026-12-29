// World, paint, and motion in one frame: element shaders inside clips and
// glass, 3D inside a transformed clip, a world panel beside View2D, and
// drag previews that keep the transform they left.
#include "ui_test_harness.h"
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/camera.h>
#ifdef AFTER_HOURS_USE_RAYLIB
#include <afterhours/src/plugins/effects.h>
#include <afterhours/src/plugins/house_of_cards.h>
#include <afterhours/src/plugins/shadow_map.h>
#endif

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace g = afterhours::graphics;

namespace {
const Color BACKDROP{24, 30, 58, 255};
const Color TEAL{20, 150, 140, 255};
const Color BRASS{212, 160, 55, 255};
const Color SHADED_RED{220, 45, 35, 255};

ComponentConfig at(float x, float y, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_skip_grid_snap(true);
}
FontManager test_fonts() {
  FontManager out;
  out.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  out.load_font(UIComponent::UNSET_FONT, get_default_font());
  return out;
}
Color pixel(const RGBACapture &c, Vector2Type p) {
  const int x = std::clamp((int)std::lround(p.x), 0, c.width - 1);
  const int y = std::clamp((int)std::lround(p.y), 0, c.height - 1);
  const size_t i = ((size_t)y * c.width + x) * 4;
  return Color{c.pixels[i], c.pixels[i + 1], c.pixels[i + 2],
               c.pixels[i + 3]};
}
bool near(Color a, Color b, int tol = 28) {
  return std::abs(a.r - b.r) <= tol && std::abs(a.g - b.g) <= tol &&
         std::abs(a.b - b.b) <= tol;
}
std::optional<RGBACapture> render(ImmTestHarness &h, bool batched) {
  auto f = test_fonts();
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), f, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
        h.root(), h.context(), f, 0.f);
  graphics::end_frame();
  return capture_render_texture_rgba(graphics::get_render_texture());
}

#ifdef AFTER_HOURS_SOKOL
constexpr g::ShaderDialect DIALECT = g::ShaderDialect::Metal;
const char *FRAGMENT = R"(
struct Uniforms { float3 colour; };
fragment float4 _main(AfterhoursFragmentIn in [[stage_in]],
                      constant Uniforms &u [[buffer(0)]]) {
  return float4(u.colour, in.color.a);
}
)";
#else
constexpr g::ShaderDialect DIALECT = g::ShaderDialect::Glsl;
const char *FRAGMENT = R"(#version 330
in vec2 fragTexCoord; in vec4 fragColor;
uniform sampler2D texture0;
uniform vec3 colour;
out vec4 finalColor;
void main() {
  finalColor = vec4(colour, texture(texture0, fragTexCoord).a * fragColor.a);
}
)";
#endif
struct Block {
  float colour[3]{0.86f, 0.18f, 0.14f};
  float pad = 0.f;
};
g::ShaderType &program() {
  static g::ShaderType shader = [] {
    g::ShaderSourceDesc desc;
    desc.fragment = FRAGMENT;
    desc.dialect = DIALECT;
    desc.label = "render seam";
    desc.uniforms = {{"colour", g::ShaderUniformKind::Vec3}};
    return g::load_shader_source(desc);
  }();
  return shader;
}
ElementShader red_shader(std::optional<ShaderClip> clip = std::nullopt) {
  ElementShader effect(program());
  effect.with_uniform_block(Block{});
  if (clip)
    effect.with_clip(*clip);
  return effect;
}

void element_in_clip(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  auto card = div(h.context(), mk(h.root(), 0),
                  at(180, 120, 240, 170)
                      .with_custom_background(Color{30, 34, 52, 255})
                      .with_rounded_corners(std::bitset<4>().set())
                      .with_corner_radii(CornerRadii{60, 0, 60, 0})
                      .with_overflow(Overflow::Hidden)
                      .with_scale(1.25f)
                      .with_skew_x(18.f));
  div(h.context(), mk(card.ent(), 0),
      at(0, 0, 240, 170)
          .with_custom_background(Color{255, 255, 255, 255})
          .disable_rounded_corners()
          .with_element_shader(red_shader(
              ShaderClip::inset_fraction(0.f, 0.f, 0.5f, 0.f))));
  h.layout_only();
  const auto m = *ui::detail::resolve_matrix_transform(card.ent());
  const auto cap = render(h, batched);
  CHECK(cap.has_value());
  if (!cap)
    return;
  CHECK(near(pixel(*cap, m.map({186, 126})), BACKDROP));
  CHECK(near(pixel(*cap, m.map({240, 200})), SHADED_RED));
  // The shader mask cut this half, not the card: the card's own fill is
  // what remains there.
  CHECK(!near(pixel(*cap, m.map({380, 200})), SHADED_RED));
}

void cube_in_clip(bool batched) {
  ImmTestHarness h;
  h.begin_frame();
  auto card = div(h.context(), mk(h.root(), 0),
                  at(180, 120, 240, 170)
                      .with_custom_background(Color{30, 34, 52, 255})
                      .with_rounded_corners(std::bitset<4>().set())
                      .with_corner_radii(CornerRadii{60, 0, 60, 0})
                      .with_overflow(Overflow::Hidden)
                      .with_scale(1.25f)
                      .with_skew_x(18.f));
  div(h.context(), mk(card.ent(), 0),
      at(0, 0, 240, 170)
          .with_transparent_bg()
          .disable_rounded_corners()
          .with_on_draw_fg([](RectangleType r) {
            Camera3D cam{};
            cam.position = {0.f, 0.f, 8.f};
            cam.target = {0.f, 0.f, 0.f};
            cam.up = {0.f, 1.f, 0.f};
            cam.fovy = 45.f;
            cam.projection = camera::PERSPECTIVE;
            draw_rectangle({r.x + 20.f, r.y + 20.f, 30.f, 30.f}, BRASS);
            begin_3d(cam);
            draw_cube({0.f, 0.f, 0.f}, 4.f, 4.f, 4.f, TEAL);
            end_3d();
            // A 2D marker after the 3D pass: it only lands here if ending
            // 3D restored the detour and UI matrix around the callback.
            draw_rectangle({r.x + 190.f, r.y + 20.f, 30.f, 30.f}, BRASS);
          }));
  h.layout_only();
  const auto m = *ui::detail::resolve_matrix_transform(card.ent());
  const auto cap = render(h, batched);
  CHECK(cap.has_value());
  if (!cap)
    return;
  CHECK(near(pixel(*cap, m.map({186, 126})), BACKDROP));
  const Color centre = pixel(*cap, m.map({300, 205}));
  const Color before = pixel(*cap, m.map({215, 155}));
  CHECK(near(before, BRASS));
  CHECK(near(centre, TEAL, 45));
  CHECK(near(pixel(*cap, m.map({385, 155})), BRASS));
}
} // namespace

TEST(element_shader_in_a_skewed_rounded_clip) {
  CHECK(g::is_shader_valid(program()));
  element_in_clip(false);
  element_in_clip(true);
}
TEST(cube_in_a_skewed_rounded_clip) {
  cube_in_clip(false);
  cube_in_clip(true);
}

TEST(element_shader_survives_glass) {
  for (bool batched : {false, true}) {
    ImmTestHarness h;
    h.begin_frame();
    div(h.context(), mk(h.root(), 0),
        at(80, 80, 300, 220).with_custom_background(TEAL).disable_rounded_corners());
    div(h.context(), mk(h.root(), 1),
        at(130, 130, 180, 120)
            .with_custom_background(Color{255, 255, 255, 255})
            .disable_rounded_corners()
            .with_backdrop_blur(12.f)
            .with_element_shader(red_shader()));
    const auto cap = render(h, batched);
    CHECK(cap.has_value());
    if (cap)
      CHECK(near(pixel(*cap, {220, 190}), SHADED_RED));
  }
}

TEST(world_panel_beside_view2d) {
  ImmTestHarness h;
  auto f = test_fonts();
  h.begin_frame();
  camera::View2D view;
  view.offset = {400.f, 300.f};
  view.target = {500.f, 300.f};
  view.zoom = 1.5f;
  const WorldCamera world{view.offset, view.target, view.zoom};
  CHECK(world.transform().m == view.transform().m);
  auto panel = div(h.context(), mk(h.root(), 0),
                   at(420, 240, 180, 130)
                       .with_world_anchor(world, 5.f)
                       .with_custom_background(Color{30, 34, 52, 255})
                       .with_rounded_corners(std::bitset<4>().set())
                       .with_corner_radii(CornerRadii{45, 0, 45, 0})
                       .with_overflow(Overflow::Hidden));
  div(h.context(), mk(panel.ent(), 0),
      at(0, 0, 180, 130).with_custom_background(BRASS).disable_rounded_corners());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  WorldQueue<ui_test::TestInputAction> q(world);
  q.panel(panel.ent().id);
  q.flush(h.context(), f);
  camera::begin(view);
  // A scissor in world units, then a draw far larger than it.
  begin_scissor_mode(620, 240, 60, 130);
  draw_rectangle({500.f, 200.f, 300.f, 220.f}, TEAL);
  end_scissor_mode();
  camera::end();
  graphics::end_frame();
  const auto cap = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value());
  if (!cap)
    return;
  CHECK(near(pixel(*cap, view.world_to_screen({425, 245})), BACKDROP));
  CHECK(near(pixel(*cap, view.world_to_screen({520, 300})), BRASS));
  CHECK(near(pixel(*cap, view.world_to_screen({650, 300})), TEAL));
  CHECK(near(pixel(*cap, view.world_to_screen({700, 300})), BACKDROP));
}

TEST(drag_preview_keeps_ancestor_and_world_scale) {
  {
    ImmTestHarness h;
    h.begin_frame();
    auto parent = div(h.context(), mk(h.root(), 0),
                      at(80, 80, 200, 150)
                          .with_transparent_bg()
                          .with_scale(2.f)
                          .with_origin(0.f, 0.f));
    auto source = div(h.context(), mk(parent.ent(), 0),
                      at(0, 0, 50, 40)
                          .with_custom_background(TEAL)
                          .disable_rounded_corners());
    auto overlay = div(h.context(), mk(h.root(), 1),
                       at(430, 320, 50, 40).with_transparent_bg());
    overlay.ent().addComponent<HasDragPreview>(source.ent().id);
    const auto cap = render(h, false);
    CHECK(cap.has_value());
    if (cap) {
      CHECK(near(pixel(*cap, {515, 385}), TEAL));
      CHECK(near(pixel(*cap, {545, 385}), BACKDROP));
    }
  }
  {
    ImmTestHarness h;
    h.begin_frame();
    const WorldCamera world{{400.f, 300.f}, {500.f, 300.f}, 1.5f};
    auto panel = div(h.context(), mk(h.root(), 0),
                     at(420, 240, 180, 130)
                         .with_world_anchor(world, 5.f)
                         .with_transparent_bg());
    auto source = div(h.context(), mk(panel.ent(), 0),
                      at(0, 0, 50, 40)
                          .with_custom_background(BRASS)
                          .disable_rounded_corners());
    auto overlay = div(h.context(), mk(h.root(), 1),
                       at(430, 320, 50, 40).with_transparent_bg());
    overlay.ent().addComponent<HasDragPreview>(source.ent().id);
    const auto cap = render(h, true);
    CHECK(cap.has_value());
    if (cap) {
      CHECK(near(pixel(*cap, {495, 370}), BRASS));
      CHECK(near(pixel(*cap, {520, 370}), BACKDROP));
    }
  }
}

#ifdef AFTER_HOURS_USE_RAYLIB
TEST(element_shader_through_a_shader_pass) {
  ImmTestHarness h;
  auto f = test_fonts();
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      at(40, 40, 160, 100)
          .with_custom_background(Color{255, 255, 255, 255})
          .disable_rounded_corners()
          .with_element_shader(red_shader()));
  h.layout_only();
  auto source = load_render_texture(320, 200);
  begin_texture_mode(source);
  graphics::clear_background(BACKDROP);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), f, 0.f);
  end_texture_mode();
  effects::ShaderPasses chain;
  CHECK(chain.add("swap", effects::Effect::load_from_memory(
                              "seam_swap", {"", R"(#version 330
in vec2 fragTexCoord; in vec4 fragColor;
uniform sampler2D texture0; uniform vec4 colDiffuse;
out vec4 finalColor;
void main(){ vec4 c=texture(texture0,fragTexCoord);
  finalColor=vec4(c.g,c.r,c.b,c.a)*colDiffuse*fragColor; }
)"})));
  auto &out = chain.apply(source);
  const auto cap = capture_render_texture_rgba(out);
  CHECK(cap.has_value());
  if (cap) {
    const Color c = pixel(*cap, {100, 80});
    CHECK(c.g > 180 && c.r < 90);
  }
  unload_render_texture(source);
}

TEST(shadow_and_card_inside_a_clip) {
  // Bake once, outside the UI. The depth pass itself runs inside the
  // clipped custom draw below, which is the seam: it has to suspend the
  // clip's scissor, nest its target, and hand the detour back.
  raylib::Model model =
      raylib::LoadModel(AFTERHOURS_MODELS_DIR "/tree-large.glb");
  CHECK(model.meshCount > 0);
  if (model.meshCount == 0)
    return;
  house_of_cards::Baked baked = house_of_cards::bake(model, 8, 64);
  house_of_cards::Cards cards = house_of_cards::upload(baked);
  raylib::UnloadModel(model);
  raylib::Shader card_shader = house_of_cards::load_shader();
  ShadowMap shadows;
  MeshType ground = upload_mesh(mesh_plane(18.f, 18.f, 1, 1));
  MeshType box = upload_mesh(mesh_cube(2.f, 3.f, 2.f));
  MaterialType grass = load_material_default();
  grass.maps[raylib::MATERIAL_MAP_DIFFUSE].color = Color{96, 168, 80, 255};
  MaterialType clay = load_material_default();
  clay.maps[raylib::MATERIAL_MAP_DIFFUSE].color = Color{198, 128, 84, 255};
  ShaderType lit = load_shadow_lit_shader();
  const MatrixType identity = model_transform({0, 0, 0}, 0.f, {1, 1, 1});
  const MatrixType box_at = model_transform({0, 1.5f, 0}, 0.f, {1, 1, 1});
  const MatrixType tree = model_transform({-4.f, 0, -2.f}, 20.f, {3, 3, 3});
  const Vector3Type light{0.55f, -1.f, 0.25f};

  ImmTestHarness h;
  h.begin_frame();
  auto card = div(h.context(), mk(h.root(), 0),
                  at(150, 100, 360, 300)
                      .with_custom_background(Color{135, 190, 230, 255})
                      .disable_rounded_corners()
                      .with_clip_path({{0.15f, 0}, {1, 0}, {1, 1}, {0, 1}, {0, 0.2f}})
                      .with_scale(1.15f)
                      .with_skew_x(10.f));
  bool depth_ran = false;
  div(h.context(), mk(card.ent(), 0),
      at(0, 0, 360, 300)
          .with_transparent_bg()
          .disable_rounded_corners()
          .with_on_draw_fg([&](RectangleType r) {
            depth_ran = shadows.render(light, {{-9, 0, -9}, {9, 4, 9}}, [&] {
              shadows.draw_caster(ground, grass, identity);
              shadows.draw_caster(box, clay, box_at);
            });
            Camera3D cam{{10.f, 8.f, 12.f},
                         {0, 0.8f, 0},
                         {0, 1, 0},
                         42.f,
                         camera::PERSPECTIVE};
            draw_rectangle({r.x + 20.f, r.y + 20.f, 30.f, 30.f}, BRASS);
            begin_3d(cam);
            Lighting lighting;
            lighting.direction = light;
            lighting.ambient = Color{70, 80, 95, 255};
            apply_lighting(lit, lighting, cam.position);
            shadows.draw_receiver(ground, grass, lit, identity);
            shadows.draw_receiver(box, clay, lit, box_at);
            house_of_cards::draw_instanced(cards, card_shader, &tree, 1, cam);
            end_3d();
            draw_rectangle({r.x + 300.f, r.y + 20.f, 30.f, 30.f}, BRASS);
          }));
  h.layout_only();
  const auto m = *ui::detail::resolve_matrix_transform(card.ent());
  const auto cap = render(h, false);
  CHECK(depth_ran);
  CHECK(cap.has_value());
  if (!cap)
    return;
  CHECK(near(pixel(*cap, m.map({156, 106})), BACKDROP));
  CHECK(near(pixel(*cap, m.map({465, 135})), BRASS));
  // Real scene pixels inside the card, and more than one of them: sky,
  // ground, box, tree card, and shadow can't all be the card's fill.
  int colours = 0;
  bool seen[8] = {};
  for (int y = 80; y < 480; y += 4)
    for (int x = 80; x < 650; x += 4) {
      const Color c = pixel(*cap, {(float)x, (float)y});
      const int bucket = (c.r > 110 ? 4 : 0) | (c.g > 110 ? 2 : 0) |
                         (c.b > 110 ? 1 : 0);
      if (!seen[bucket]) {
        seen[bucket] = true;
        colours++;
      }
    }
  CHECK(colours >= 4);
}
#endif

int main() {
  graphics::Config c;
  c.display = graphics::DisplayMode::Headless;
  c.width = 800;
  c.height = 600;
  if (!graphics::init(c))
    return 1;
  const int r = ui_test::run_registered_tests("render seams");
  graphics::shutdown();
  return r;
}

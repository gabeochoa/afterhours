// Cards casting, cards receiving, and card edges under MSAA.
//
// Everything here is a comparison against the same scene without the
// feature, because a shadow test that samples one pixel it hopes is in
// shadow passes for the wrong reasons as soon as the scene moves. A
// shadow darkens a lot of pixels and brightens none; a coverage edge has
// pixels that are part background where an alpha test has almost none.
//
// AH_SHOT_DIR=<dir> writes the picture the PR shows.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/house_of_cards.h>

using namespace afterhours;
namespace hoc = afterhours::house_of_cards;

static int checks = 0, failures = 0;
static void check(bool ok, const std::string &what) {
  ++checks;
  if (!ok) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

// A multisampled framebuffer, because raylib's render textures aren't one
// (load_msaa_render_texture ignores its sample count) and a window isn't
// available headless. This is the test's own scaffolding, not library API.
extern "C" {
void glGenFramebuffers(int, unsigned int *);
void glGenRenderbuffers(int, unsigned int *);
void glBindFramebuffer(unsigned int, unsigned int);
void glBindRenderbuffer(unsigned int, unsigned int);
void glRenderbufferStorageMultisample(unsigned int, int, unsigned int, int, int);
void glFramebufferRenderbuffer(unsigned int, unsigned int, unsigned int, unsigned int);
unsigned int glCheckFramebufferStatus(unsigned int);
void glBlitFramebuffer(int, int, int, int, int, int, int, int, unsigned int, unsigned int);
void glDeleteFramebuffers(int, const unsigned int *);
void glDeleteRenderbuffers(int, const unsigned int *);
}

struct Scene {
  hoc::Cards cards;
  raylib::Model ground{};
  std::vector<MatrixType> trees;
  Lighting light;
  Camera3D camera{};
  ShadowMap shadows;
  ShaderType caster{}, card_shadow{}, card_plain{}, ground_shadow{}, ground_plain{};

  void build(const char *model_path) {
    light.direction = {-0.62f, -1.f, -0.34f};
    light.light = {255, 238, 205, 255};
    light.ambient = {96, 110, 140, 255};
    auto model = raylib::LoadModel(model_path);
    auto baked = hoc::bake(model);
    cards = hoc::upload(baked);
    hoc::unload(baked);
    raylib::UnloadModel(model);
    ground = raylib::LoadModelFromMesh(raylib::GenMeshPlane(34.f, 34.f, 1, 1));
    ground.materials[0].maps[raylib::MATERIAL_MAP_DIFFUSE].color =
        raylib::Color{126, 150, 96, 255};
    // One tall tree and a row down-light of it, so cards have something of
    // their own kind to be shadowed by.
    trees.push_back(model_transform({-2.5f, 0, -1.f}, 20.f, {2.4f, 2.4f, 2.4f}));
    for (int i = 0; i < 7; i++)
      trees.push_back(model_transform(
          {-6.f + static_cast<float>(i) * 2.1f, 0,
           2.5f + static_cast<float>(i % 3) * 1.6f},
          static_cast<float>(i * 53), {1.15f, 1.15f, 1.15f}));
    for (int i = 0; i < 6; i++)
      trees.push_back(model_transform(
          {-7.f + static_cast<float>(i) * 2.8f, 0, -5.5f},
          static_cast<float>(i * 71), {1.4f, 1.4f, 1.4f}));
    camera.position = {8.5f, 7.5f, 13.5f};
    camera.target = {-0.5f, 1.2f, 0};
    camera.up = {0, 1, 0};
    camera.fovy = 42.f;
    camera.projection = raylib::CAMERA_PERSPECTIVE;
    shadows = load_shadow_map(1024);
    caster = hoc::load_shadow_caster_shader();
    card_shadow = hoc::load_shader({.lighting = DEFAULT_LIGHTING, .shadow_map = true});
    card_plain = hoc::load_shader(DEFAULT_LIGHTING);
    ground_shadow = load_lit_shader({.shadow_map = true});
    ground_plain = load_lit_shader();
  }

  void cast() {
    begin_shadow_map(shadows, shadow_view({0, 1.f, 0}, light.direction, 11.f));
    hoc::draw_shadow_casters(cards, caster, trees.data(),
                             static_cast<int>(trees.size()), shadows);
    end_shadow_map(shadows);
  }

  // shadowed=false draws the identical scene with shaders that have no
  // map in them, which is what main did.
  raylib::Image render(int w, int h, bool shadowed, bool with_ground = true,
                       raylib::Color bg = {150, 190, 224, 255}) {
    cast();
    auto rt = raylib::LoadRenderTexture(w, h);
    raylib::BeginTextureMode(rt);
    raylib::ClearBackground(bg);
    draw_scene(shadowed, with_ground);
    raylib::EndTextureMode();
    raylib::Image img = hoc::detail::read_target(rt);
    raylib::UnloadRenderTexture(rt);
    return img;
  }

  void draw_scene(bool shadowed, bool with_ground) {
    raylib::BeginMode3D(camera);
    if (with_ground) {
      ShaderType gs = shadowed ? ground_shadow : ground_plain;
      ground.materials[0].shader = gs;
      apply_lighting(gs, light, camera.position);
      if (shadowed) {
        apply_shadow_map(gs, shadows);
        set_model_shadow_map(ground, shadows);
      }
      raylib::DrawModel(ground, {0, 0, 0}, 1.f, raylib::WHITE);
    }
    ShaderType cs = shadowed ? card_shadow : card_plain;
    apply_lighting(cs, light, camera.position);
    if (shadowed) hoc::apply_shadow_map(cards, cs, shadows);
    hoc::draw_instanced(cards, cs, trees.data(), static_cast<int>(trees.size()),
                        camera, 2);
    raylib::EndMode3D();
  }
};

struct Diff { long darker = 0, brighter = 0, same = 0; double mean_dark = 0; };
static Diff compare(const raylib::Image &a, const raylib::Image &b) {
  // How b differs from a, by luma.
  auto *pa = static_cast<const raylib::Color *>(a.data);
  auto *pb = static_cast<const raylib::Color *>(b.data);
  Diff d; double total = 0;
  for (int i = 0; i < a.width * a.height; i++) {
    const int la = pa[i].r + pa[i].g + pa[i].b;
    const int lb = pb[i].r + pb[i].g + pb[i].b;
    if (lb < la - 24) { d.darker++; total += la - lb; }
    else if (lb > la + 24) d.brighter++;
    else d.same++;
  }
  d.mean_dark = d.darker ? total / static_cast<double>(d.darker) : 0;
  return d;
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 640; cfg.height = 640;
  if (!graphics::init(cfg)) return 1;
  Scene s;
  s.build(AFTERHOURS_MODELS_DIR "/tree-large.glb");
  check(s.shadows.valid(), "a shadow map framebuffer");
  check(graphics::is_shader_valid(s.caster), "the caster shader compiles");
  check(graphics::is_shader_valid(s.card_shadow), "the receiving card shader compiles");
  check(graphics::is_shader_valid(s.ground_shadow), "the receiving model shader compiles");

  // Cards cast on the ground.
  auto plain = s.render(640, 640, false);
  auto shadowed = s.render(640, 640, true);
  Diff d = compare(plain, shadowed);
  std::printf("  ground+cards: %ld darker (mean %.0f), %ld brighter, %ld same\n",
              d.darker, d.mean_dark, d.brighter, d.same);
  check(d.darker > 4000, "cards put a real shadow on the ground");
  check(d.brighter < d.darker / 20, "a shadow doesn't brighten the scene");
  check(d.same > 640L * 640 / 2, "most of the scene is untouched");

  // Cards receive, with no ground to take the credit.
  auto cards_plain = s.render(640, 640, false, false);
  auto cards_shadowed = s.render(640, 640, true, false);
  Diff c = compare(cards_plain, cards_shadowed);
  std::printf("  cards only:   %ld darker (mean %.0f), %ld brighter\n",
              c.darker, c.mean_dark, c.brighter);
  check(c.darker > 300, "cards are shadowed by cards");
  check(c.brighter < 200, "receiving doesn't brighten cards either");

  // The map is a function of the casters: an empty pass shadows nothing.
  begin_shadow_map(s.shadows, shadow_view({0, 1.f, 0}, s.light.direction, 11.f));
  end_shadow_map(s.shadows);
  auto rt = raylib::LoadRenderTexture(640, 640);
  raylib::BeginTextureMode(rt);
  raylib::ClearBackground({150, 190, 224, 255});
  s.draw_scene(true, true);
  raylib::EndTextureMode();
  auto empty = hoc::detail::read_target(rt);
  raylib::UnloadRenderTexture(rt);
  Diff e = compare(plain, empty);
  std::printf("  empty map:    %ld darker\n", e.darker);
  check(e.darker < 200, "an empty shadow map shadows nothing");

#if !defined(_WIN32)
  // Alpha to coverage, in a 4x multisampled target. A blue background the
  // tree has almost none of, so a partly-covered edge pixel is one with
  // real blue and real tree in it at once.
  const int W = 512, H = 512;
  unsigned int fbo = 0, rb[2] = {0, 0};
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(0x8D40, fbo);
  glGenRenderbuffers(2, rb);
  glBindRenderbuffer(0x8D41, rb[0]);
  glRenderbufferStorageMultisample(0x8D41, 4, 0x8058, W, H); // RGBA8
  glFramebufferRenderbuffer(0x8D40, 0x8CE0, 0x8D41, rb[0]);
  glBindRenderbuffer(0x8D41, rb[1]);
  glRenderbufferStorageMultisample(0x8D41, 4, 0x81A6, W, H); // DEPTH24
  glFramebufferRenderbuffer(0x8D40, 0x8D00, 0x8D41, rb[1]);
  const bool msaa_ok = glCheckFramebufferStatus(0x8D40) == 0x8CD5;
  glBindFramebuffer(0x8D40, 0);
  check(msaa_ok, "a 4x multisampled target");
  if (msaa_ok) {
    ShaderType atc = hoc::load_shader({.alpha_to_coverage = true});
    ShaderType tested = hoc::load_shader();
    check(graphics::is_shader_valid(atc), "the coverage card shader compiles");
    const MatrixType one = model_transform({0, 0, 0}, 25.f, {3.f, 3.f, 3.f});
    Camera3D cam{};
    cam.position = {5.f, 4.f, 8.f}; cam.target = {0, 2.6f, 0};
    cam.up = {0, 1, 0}; cam.fovy = 40.f;
    cam.projection = raylib::CAMERA_PERSPECTIVE;
    auto shoot = [&](ShaderType shader, bool coverage) {
      auto out = raylib::LoadRenderTexture(W, H);
      raylib::BeginTextureMode(out);       // viewport and matrices
      glBindFramebuffer(0x8D40, fbo);      // ...into the multisampled one
      raylib::ClearBackground({0, 0, 255, 255});
      raylib::BeginMode3D(cam);
      hoc::draw_instanced(s.cards, shader, &one, 1, cam,
                          hoc::DrawOptions{.parallax_steps = 2,
                                           .alpha_to_coverage = coverage});
      raylib::EndMode3D();
      glBindFramebuffer(0x8CA8, fbo);      // READ
      glBindFramebuffer(0x8CA9, out.id);   // DRAW: resolve
      glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, 0x4000, 0x2600);
      glBindFramebuffer(0x8D40, out.id);
      raylib::EndTextureMode();
      raylib::Image img = hoc::detail::read_target(out);
      raylib::UnloadRenderTexture(out);
      return img;
    };
    auto a_img = shoot(atc, true);
    auto t_img = shoot(tested, false);
    // The alpha test's pixels are background or tree, nothing between:
    // the shader runs once per pixel and its discard takes every sample
    // with it. So a partly-covered pixel is one the coverage draw changed
    // into something that is neither -- counted against the alpha test of
    // the identical scene, rather than against a colour I guessed.
    auto *pa = static_cast<const raylib::Color *>(a_img.data);
    auto *pt = static_cast<const raylib::Color *>(t_img.data);
    long partial = 0, a_cov = 0, t_cov = 0, changed_interior = 0;
    for (int i = 0; i < W * H; i++) {
      const bool a_bg = pa[i].b > 245 && pa[i].r < 10;
      const bool t_bg = pt[i].b > 245 && pt[i].r < 10;
      if (!a_bg) a_cov++;
      if (!t_bg) t_cov++;
      const int diff = std::abs(pa[i].r - pt[i].r) + std::abs(pa[i].g - pt[i].g) +
                       std::abs(pa[i].b - pt[i].b);
      if (diff > 30 && !a_bg) partial++;
      // Away from the edge the two draws must agree, or coverage is
      // shading the tree differently rather than edging it.
      if (diff > 30 && pa[i].b < 120 && pt[i].b < 120) changed_interior++;
    }
    std::printf("  MSAA edges: %ld partly-covered px, silhouette %ld vs %ld, "
                "%ld interior px changed\n", partial, a_cov, t_cov,
                changed_interior);
    check(a_cov > 20000 && t_cov > 20000, "the tree draws in both");
    check(partial > 400,
          "coverage gives the edge partly-covered pixels the alpha test can't");
    check(std::abs(a_cov - t_cov) < t_cov / 8, "the silhouette doesn't move");
    check(changed_interior < partial / 4, "the interior is the same tree");
    if (const char *dir = std::getenv("AH_SHOT_DIR")) {
      std::filesystem::create_directories(dir);
      raylib::ExportImage(a_img, (std::string(dir) + "/atc.png").c_str());
      raylib::ExportImage(t_img, (std::string(dir) + "/alpha-test.png").c_str());
    }
    raylib::UnloadImage(a_img);
    raylib::UnloadImage(t_img);
  }
  glDeleteFramebuffers(1, &fbo);
  glDeleteRenderbuffers(2, rb);
#endif

  if (const char *dir = std::getenv("AH_SHOT_DIR")) {
    std::filesystem::create_directories(dir);
    auto shot = s.render(960, 640, true);
    raylib::ExportImage(shot, (std::string(dir) + "/card-shadows.png").c_str());
    auto before = s.render(960, 640, false);
    raylib::ExportImage(before, (std::string(dir) + "/card-no-shadows.png").c_str());
    raylib::UnloadImage(shot);
    raylib::UnloadImage(before);
  }
  std::printf("card_shadow_alpha_test: %d/%d checks passed\n", checks - failures,
              checks);
  graphics::shutdown();
  return failures ? 1 : 0;
}

// Textured meshes without a caller-built material: draw_mesh_textured,
// atlas-region UVs, and the tiled cube/quad. The same file runs on raylib
// and sokol, and both sides assert real pixels, because the interesting
// failures here (a region that leaks the rest of the atlas, tiling that
// clamps, a material that eats the caller's texture) are all invisible in
// a draw list.

// No stb_image_write implementation here: raylib and sokol both link one.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <vector>

#include "../src/drawing_helpers.h"
#include "../src/drawing_helpers_3d.h"
#include "../src/capture_async.h"
#include "../src/graphics.h"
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

static constexpr int W = 480;
static constexpr int H = 480;
static const Color kBg{18, 22, 34, 255};
static const Color kWhite{255, 255, 255, 255};
static const Color kRed{235, 40, 40, 255};
static const Color kGreen{35, 190, 85, 255};
static const Color kBlue{35, 90, 235, 255};
static const Color kYellow{245, 205, 35, 255};
static const Color kMagenta{255, 0, 255, 255};

static bool near_pixel(const RGBACapture &c, size_t i, Color want,
                       int tol = 14) {
  return std::abs(int(c.pixels[i]) - want.r) <= tol &&
         std::abs(int(c.pixels[i + 1]) - want.g) <= tol &&
         std::abs(int(c.pixels[i + 2]) - want.b) <= tol;
}
static long count_color(const RGBACapture &c, Color want, int tol = 14) {
  long n = 0;
  for (size_t i = 0; i + 3 < c.pixels.size(); i += 4)
    if (near_pixel(c, i, want, tol))
      n++;
  return n;
}
static void centroid(const RGBACapture &c, Color want, double &x, double &y) {
  double sx = 0, sy = 0;
  long n = 0;
  for (int py = 0; py < c.height; py++)
    for (int px = 0; px < c.width; px++)
      if (near_pixel(c, (size_t(py) * c.width + px) * 4, want)) {
        sx += px;
        sy += py;
        n++;
      }
  x = n ? sx / n : -1;
  y = n ? sy / n : -1;
}

// One headless frame. Sokol's headless frame already renders into its own
// target; raylib needs a texture pass of ours, since its windowless
// begin_drawing has no framebuffer to read back.
static RGBACapture render(const std::function<void()> &draw) {
#ifdef AFTER_HOURS_SOKOL
  g::begin_drawing();
  g::clear_background(kBg);
  draw();
  g::end_drawing();
  auto shot = capture_render_texture_rgba(g::get_render_texture());
  return shot ? *shot : RGBACapture{};
#else
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  g::clear_background(kBg);
  draw();
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  return shot ? *shot : RGBACapture{};
#endif
}

static void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir)
    return;
  std::filesystem::create_directories(dir);
  capture_async::save_png(c, std::filesystem::path(dir) / name);
}

static TextureType make_texture(int w, int h,
                                const std::function<Color(int, int)> &at) {
  std::vector<uint8_t> px(size_t(w) * h * 4);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const Color c = at(x, y);
      const size_t i = (size_t(y) * w + x) * 4;
      px[i] = c.r;
      px[i + 1] = c.g;
      px[i + 2] = c.b;
      px[i + 3] = c.a;
    }
  return load_texture_from_rgba(px.data(), w, h, g::TEXTURE_FILTER_POINT);
}

static Camera3D straight_on() {
  Camera3D cam{};
  cam.position = {0, 0, 10};
  cam.target = {0, 0, 0};
  cam.up = {0, 1, 0};
  cam.fovy = 45;
  cam.projection = camera::PERSPECTIVE;
  return cam;
}

static RGBACapture quad_scene(TextureType tex, Vector2Type repeats,
                              Color tint = kWhite) {
  Camera3D cam = straight_on();
  return render([&] {
    begin_3d(cam);
    draw_textured_quad_3d(tex, {-2.5f, -2.5f, 0}, {2.5f, -2.5f, 0},
                          {2.5f, 2.5f, 0}, {-2.5f, 2.5f, 0}, tint, repeats);
    end_3d();
  });
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("textured_mesh_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "textured mesh test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  // --- remap maths, exactly ---
  CpuMesh uv;
  uv.texcoords = {{0, 0}, {1, 0}, {1, 1}, {0.25f, 0.5f}};
  check(remap_texcoords(uv, RectangleType{32, 16, 32, 48}, {128, 64}),
        "remap accepts a real region");
  check(uv.texcoords[0].x == 0.25f && uv.texcoords[0].y == 0.25f,
        "remap puts (0,0) on the region's top-left");
  check(uv.texcoords[2].x == 0.5f && uv.texcoords[2].y == 1.f,
        "remap puts (1,1) on the region's bottom-right");
  check(uv.texcoords[3].x == 0.3125f && uv.texcoords[3].y == 0.625f,
        "remap is linear inside the region");
  CpuMesh flipped;
  flipped.texcoords = {{0, 0}, {1, 1}};
  check(remap_texcoords(flipped, RectangleType{64, 0, -64, 64}, {64, 64}) &&
            flipped.texcoords[0].x == 1.f && flipped.texcoords[1].x == 0.f,
        "a negative width flips the axis");
  CpuMesh untouched;
  untouched.texcoords = {{0.5f, 0.5f}};
  check(!remap_texcoords(untouched, RectangleType{0, 0, 0, 8}, {64, 64}) &&
            untouched.texcoords[0].x == 0.5f,
        "a zero-width region is refused and changes nothing");
  check(!remap_texcoords(untouched, RectangleType{0, 0, 8, 8}, {0, 64}),
        "a texture with no width is refused");
  CpuMesh bare;
  check(!remap_texcoords(bare, RectangleType{0, 0, 8, 8}, {64, 64}),
        "a mesh with no texcoords is refused");

  // An atlas whose left half is a colour that must never appear on the
  // cube, and whose right half is a red/blue checker.
  TextureType atlas = make_texture(64, 64, [](int x, int y) {
    if (x < 32)
      return kMagenta;
    return ((x - 32) / 8 + y / 8) % 2 ? kBlue : kRed;
  });
  TextureType quads = make_texture(32, 32, [](int x, int y) {
    return y < 16 ? (x < 16 ? kRed : kGreen) : (x < 16 ? kBlue : kYellow);
  });
  TextureType stripes = make_texture(
      32, 8, [](int x, int) { return x < 16 ? kRed : kBlue; });
  set_texture_wrap(stripes, TEXTURE_WRAP_REPEAT);
  set_texture_wrap(quads, TEXTURE_WRAP_REPEAT);

  // --- orientation: the four quadrants land in the four corners ---
  auto shot = quad_scene(quads, {1, 1});
  check(shot.width == W && shot.height == H, "capture has the frame's size");
  double x = 0, y = 0;
  centroid(shot, kRed, x, y);
  std::printf("  quadrants: red centroid %.1f,%.1f red %ld green %ld blue "
              "%ld yellow %ld\n",
              x, y, count_color(shot, kRed), count_color(shot, kGreen),
              count_color(shot, kBlue), count_color(shot, kYellow));
  check(count_color(shot, kRed) > 4000 && count_color(shot, kGreen) > 4000 &&
            count_color(shot, kBlue) > 4000 && count_color(shot, kYellow) > 4000,
        "all four quadrants render");
  check(x < W / 2 && y < H / 2, "texture top-left is screen top-left");
  centroid(shot, kYellow, x, y);
  check(x > W / 2 && y > H / 2, "texture bottom-right is screen bottom-right");
  centroid(shot, kGreen, x, y);
  check(x > W / 2 && y < H / 2, "texture top-right is screen top-right");

  // The neighbouring billboard shares the binding, so it shares the proof:
  // sokol's version bound a texture without enabling texturing and drew
  // its bare tint.
  {
    Camera3D cam = straight_on();
    shot = render([&] {
      begin_3d(cam);
      draw_billboard_rec(cam, quads, RectangleType{0, 0, 32, 32}, {0, 0, 0},
                         {4, 4}, kWhite);
      end_3d();
    });
    check(count_color(shot, kRed) > 1000 && count_color(shot, kYellow) > 1000,
          "the billboard samples its texture too");
  }

  // --- tiling: two repeats of a red/blue pair make four runs ---
  shot = quad_scene(stripes, {2, 1});
  std::vector<char> runs;
  for (int px = 0; px < W; px++) {
    const size_t i = (size_t(H / 2) * W + px) * 4;
    const char c = near_pixel(shot, i, kRed)    ? 'R'
                   : near_pixel(shot, i, kBlue) ? 'B'
                                               : '.';
    if (c != '.' && (runs.empty() || runs.back() != c))
      runs.push_back(c);
  }
  std::printf("  tiling: centre-row runs %.*s, red %ld blue %ld\n",
              int(runs.size()), runs.data(), count_color(shot, kRed),
              count_color(shot, kBlue));
  check(runs == std::vector<char>({'R', 'B', 'R', 'B'}),
        "repeats=2 tiles the pair twice instead of clamping");
  auto single = quad_scene(stripes, {1, 1});
  check(count_color(single, kRed) > 8000 && count_color(single, kBlue) > 8000,
        "repeats=1 still draws one red half and one blue half");

  // --- tint multiplies, and a missing texture draws nothing ---
  shot = quad_scene(quads, {1, 1}, Color{255, 0, 0, 255});
  check(count_color(shot, kGreen) == 0 && count_color(shot, kBlue) == 0,
        "a red tint removes the green and blue quadrants");
  check(count_color(shot, Color{235, 0, 0, 255}) > 4000,
        "the red quadrant survives its own tint");
  shot = quad_scene(TextureType{}, {1, 1});
  check(count_color(shot, kBg) == long(W) * H,
        "an empty texture draws nothing at all");
  shot = quad_scene(quads, {0, 1});
  check(count_color(shot, kBg) == long(W) * H,
        "zero repeats draws nothing at all");

  // --- the uploaded, region-mapped cube ---
  CpuMesh cpu = mesh_cube(2.6f, 2.6f, 2.6f);
  check(remap_texcoords(cpu, RectangleType{32, 0, 32, 64}, {64, 64}),
        "the checker region maps onto the cube");
  MeshType mesh = upload_mesh(cpu);
  Camera3D angled{};
  angled.position = {5, 4, 7};
  angled.target = {0, 0, 0};
  angled.up = {0, 1, 0};
  angled.fovy = 45;
  angled.projection = camera::PERSPECTIVE;
  auto cube_shot = render([&] {
    begin_3d(angled);
    draw_mesh_textured(mesh, atlas, matrix_identity(), kWhite);
    end_3d();
  });
  std::printf("  region cube: red %ld blue %ld magenta %ld\n",
              count_color(cube_shot, kRed), count_color(cube_shot, kBlue),
              count_color(cube_shot, kMagenta));
  check(count_color(cube_shot, kRed) > 3000 &&
            count_color(cube_shot, kBlue) > 3000,
        "the checker reaches the uploaded mesh");
  check(count_color(cube_shot, kMagenta) == 0,
        "no pixel comes from outside the region");

  // --- lifetime: the material must not eat the caller's texture ---
  // Draw it again, read the texture back, then unload the mesh and draw
  // the same atlas as a quad. Any of those fail if the borrowed material
  // unloaded, or kept, what it only pointed at.
  auto again = render([&] {
    begin_3d(angled);
    draw_mesh_textured(mesh, atlas, matrix_identity(), kWhite);
    end_3d();
  });
  check(again.pixels == cube_shot.pixels,
        "the second textured mesh draw is byte-identical");
  auto back = read_texture_rgba(atlas);
  check(back && back->width == 64 && back->height == 64 &&
            count_color(*back, kMagenta) > 1500,
        "the atlas is still alive and intact after mesh draws");
  // A plain draw_mesh straight after must not inherit the texture either.
  auto plain = render([&] {
    begin_3d(angled);
    draw_mesh(mesh, matrix_identity(), Color{150, 155, 165, 255});
    end_3d();
  });
  check(count_color(plain, kRed) == 0 && count_color(plain, kBlue) == 0,
        "draw_mesh after a textured draw stays untextured");
  check(count_color(plain, Color{150, 155, 165, 255}) > 5000,
        "the plain mesh still renders in its tint");

  // --- before/after of one scene ---
  const MatrixType left = matrix_multiply(matrix_rotate_y(0.5f),
                                          matrix_translate(-2.2f, 0, 0));
  auto before = render([&] {
    begin_3d(angled);
    draw_plane({0, -1.7f, 0}, {11, 7}, Color{46, 54, 72, 255});
    draw_mesh(mesh, left, Color{150, 155, 165, 255});
    draw_cube({2.4f, -0.2f, 0}, 2.2f, 2.2f, 2.2f, Color{110, 116, 128, 255});
    end_3d();
  });
  auto after = render([&] {
    begin_3d(angled);
    draw_textured_quad_3d(stripes, {-5.5f, -1.7f, 3.5f}, {5.5f, -1.7f, 3.5f},
                          {5.5f, -1.7f, -3.5f}, {-5.5f, -1.7f, -3.5f},
                          Color{190, 195, 210, 255}, {4, 2});
    draw_mesh_textured(mesh, atlas, left, kWhite);
    draw_textured_cube(quads, {2.4f, -0.2f, 0}, 2.2f, 2.2f, 2.2f, kWhite,
                       {2, 2});
    end_3d();
  });
  std::printf("  scene: before textured %ld, after red %ld blue %ld green "
              "%ld yellow %ld magenta %ld\n",
              count_color(before, kRed) + count_color(before, kBlue),
              count_color(after, kRed), count_color(after, kBlue),
              count_color(after, kGreen), count_color(after, kYellow),
              count_color(after, kMagenta));
  check(count_color(before, kRed) + count_color(before, kBlue) == 0,
        "the old path's scene has no texture in it");
  check(count_color(after, kRed) > 3000 && count_color(after, kBlue) > 3000 &&
            count_color(after, kGreen) > 500 &&
            count_color(after, kYellow) > 500,
        "the same scene carries the region cube, tiled cube and floor");
  check(count_color(after, kMagenta) == 0,
        "the atlas's other half still never appears");
  write_shot(before, "before.png");
  write_shot(after, "after.png");

  capture::enable();
  capture::clear();
  render([&] {
    begin_3d(angled);
    draw_mesh_textured(mesh, atlas, left, kWhite);
    draw_textured_cube(quads, {2, 0, 0}, 1, 1, 1, kWhite);
    draw_mesh_textured(mesh, TextureType{}, left, kWhite);
    end_3d();
  });
  int textured_ops = 0, cube_ops = 0;
  for (const auto &c : capture::calls()) {
    textured_ops += c.op == "mesh_textured";
    cube_ops += c.op == "textured_cube";
  }
  check(textured_ops == 1 && cube_ops == 1,
        "drawable textured draws record once; the empty one doesn't");

  // --- vertex colours and a texture on the same non-indexed mesh ---
  // These landed in different PRs, each assuming the other's absence: the
  // textured path read indices only and ignored colours. A red vertex
  // colour over the quadrants must leave the red quadrant and take the
  // green and blue out, on raylib's uploaded mesh and sokol's CPU path.
  {
    CpuMesh coloured;
    const Vector3Type a{-2.5f, -2.5f, 0}, b{2.5f, -2.5f, 0},
        c{2.5f, 2.5f, 0}, d{-2.5f, 2.5f, 0};
    coloured.vertices = {a, b, c, a, c, d};
    coloured.normals.assign(6, {0, 0, 1});
    coloured.texcoords = {{0, 1}, {1, 1}, {1, 0}, {0, 1}, {1, 0}, {0, 0}};
    coloured.colors.assign(6, Color{255, 0, 0, 255});
    MeshType flat = upload_mesh(coloured);
    Camera3D cam = straight_on();
    shot = render([&] {
      begin_3d(cam);
      draw_mesh_textured(flat, quads, matrix_identity(), kWhite);
      end_3d();
    });
    check(count_color(shot, Color{235, 0, 0, 255}) > 4000,
          "a non-indexed textured mesh draws, in its vertex colour");
    check(count_color(shot, kGreen) == 0 && count_color(shot, kBlue) == 0,
          "the vertex colour multiplies the texture, not just the tint");
    unload_mesh(flat);
  }

  unload_mesh(mesh);
  shot = quad_scene(atlas, {1, 1});
  check(count_color(shot, kMagenta) > 8000,
        "unloading the mesh leaves the atlas drawable");
  unload_texture(atlas);
  unload_texture(quads);
  unload_texture(stripes);
  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

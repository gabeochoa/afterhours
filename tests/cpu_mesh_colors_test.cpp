// cpu_mesh_colors_test.cpp
// One mesh carrying its own tints. Rock Bottom split its quarry into
// thousands of meshes by tint before packing a raw raylib mesh by hand,
// and its piles are a non-indexed coloured mesh whose draw range shrinks
// as stones leave. The test renders all of that headless: a triangle with
// three distinct corners, an uncoloured mesh compared byte for byte
// against a white-coloured one, a shrinking pile, and the uploads that
// have to refuse rather than narrow an index into a different vertex.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static std::vector<std::string> captured;
static int log_count(const std::string &needle) {
  int n = 0;
  for (const auto &l : captured)
    if (l.find(needle) != std::string::npos) n++;
  return n;
}

static constexpr int W = 480, H = 320;
static Color px(const RGBACapture &c, int x, int y) {
  x = std::max(0, std::min(c.width - 1, x));
  y = std::max(0, std::min(c.height - 1, y));
  const size_t i = (static_cast<size_t>(y) * c.width + x) * 4;
  return Color{c.pixels[i], c.pixels[i + 1], c.pixels[i + 2], c.pixels[i + 3]};
}
static int non_bg(const RGBACapture &c) {
  int n = 0;
  for (size_t i = 0; i + 3 < c.pixels.size(); i += 4)
    if (c.pixels[i] != 18 || c.pixels[i + 1] != 22 || c.pixels[i + 2] != 30)
      n++;
  return n;
}
static void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir) return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img, (std::filesystem::path(dir) / name).string().c_str());
}
static MatrixType identity() {
  MatrixType m{};
  m.m0 = m.m5 = m.m10 = m.m15 = 1.f;
  return m;
}
static Camera3D front_camera() {
  Camera3D cam{};
  cam.position = {0, 0, 9};
  cam.target = {0, 0, 0};
  cam.up = {0, 1, 0};
  cam.fovy = 45.f;
  cam.projection = raylib::CAMERA_PERSPECTIVE;
  return cam;
}
template <typename Fn> static RGBACapture render(Camera3D cam, Fn &&draw) {
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  graphics::clear_background(Color{18, 22, 30, 255});
  begin_3d(cam);
  draw();
  end_3d();
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  return shot.value_or(RGBACapture{});
}
static Color at(const RGBACapture &c, Camera3D cam, Vector3Type p) {
  const Vector2Type s = get_world_to_screen(p, cam, W, H);
  return px(c, (int)std::lround(s.x), (int)std::lround(s.y));
}

// A heightfield with a colour per vertex: teal in the hollows through sand
// to rust on the tops. Non-indexed, the way a chunk of shaded scenery
// arrives.
static CpuMesh quarry(bool coloured) {
  CpuMesh mesh;
  constexpr int NX = 28, NZ = 18;
  const auto height = [](float x, float z) {
    return 0.9f * std::sin(x * 0.85f) * std::cos(z * 1.1f) +
           0.55f * std::sin((x + z) * 1.7f) + 0.8f * std::exp(-(x * x + z * z) / 7.f);
  };
  const auto colour = [](float h) {
    const float t = std::max(0.f, std::min(1.f, (h + 1.1f) / 2.6f));
    const auto mix = [](Color a, Color b, float u) {
      const auto ch = [&](int x, int y) {
        return (unsigned char)std::lround(x + (y - x) * u);
      };
      return Color{ch(a.r, b.r), ch(a.g, b.g), ch(a.b, b.b), 255};
    };
    return t < 0.5f ? mix(Color{18, 110, 120, 255}, Color{225, 200, 140, 255},
                          t * 2)
                    : mix(Color{225, 200, 140, 255}, Color{190, 70, 40, 255},
                          (t - 0.5f) * 2);
  };
  const auto point = [&](int i, int j) {
    const float x = -5.f + 10.f * i / NX, z = -3.4f + 6.8f * j / NZ;
    return Vector3Type{x, height(x, z), z};
  };
  for (int j = 0; j < NZ; j++)
    for (int i = 0; i < NX; i++) {
      const Vector3Type a = point(i, j), b = point(i + 1, j);
      const Vector3Type c = point(i, j + 1), d = point(i + 1, j + 1);
      for (const Vector3Type v : {a, c, b, b, c, d}) {
        mesh.vertices.push_back(v);
        mesh.normals.push_back({0, 1, 0});
        mesh.texcoords.push_back({0, 0});
        if (coloured) mesh.colors.push_back(colour(v.y));
      }
    }
  return mesh;
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "cpu mesh colors test";
  if (!graphics::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  log_sink_fn = [](const char *level, const char *message) {
    captured.emplace_back(std::string(level) + " " + message);
  };
  Camera3D cam = front_camera();

  // --- Three corners, three colours ---------------------------------------
  CpuMesh tri;
  tri.vertices = {{-3, -2, 0}, {3, -2, 0}, {0, 2.5f, 0}};
  tri.colors = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 255}};
  check(tri.triangle_count() == 1 && !tri.indexed(),
        "a mesh with no indices counts its vertices");
  MeshType tri_mesh = upload_mesh(tri);
  const RGBACapture corners = render(cam, [&] {
    draw_mesh(tri_mesh, identity(), Color{255, 255, 255, 255});
  });
  const Color red = at(corners, cam, {-2.55f, -1.8f, 0});
  const Color green = at(corners, cam, {2.55f, -1.8f, 0});
  const Color blue = at(corners, cam, {0, 2.1f, 0});
  const Color middle = at(corners, cam, {0, -0.5f, 0});
  printf("  corners rgb(%d,%d,%d) rgb(%d,%d,%d) rgb(%d,%d,%d), centre rgb(%d,%d,%d)\n",
         red.r, red.g, red.b, green.r, green.g, green.b, blue.r, blue.g,
         blue.b, middle.r, middle.g, middle.b);
  check(red.r > 200 && red.g < 60 && red.b < 60, "the red corner is red");
  check(green.g > 200 && green.r < 60 && green.b < 60,
        "the green corner is green");
  check(blue.b > 200 && blue.r < 60 && blue.g < 60, "the blue corner is blue");
  check(middle.r > 40 && middle.g > 40 && middle.b > 40,
        "colours interpolate across the face rather than snapping per triangle");
  const RGBACapture tinted = render(cam, [&] {
    draw_mesh(tri_mesh, identity(), Color{0, 255, 0, 255});
  });
  const Color killed = at(tinted, cam, {-2.55f, -1.8f, 0});
  check(killed.r < 15 && killed.g < 60,
        "the tint multiplies vertex colours, so a green tint kills the red corner");
  unload_mesh(tri_mesh);

  // --- Uncoloured renders exactly as it did --------------------------------
  CpuMesh cube = mesh_cube(3, 3, 3);
  CpuMesh white_cube = cube;
  white_cube.colors.assign(cube.vertices.size(), Color{255, 255, 255, 255});
  MeshType plain = upload_mesh(cube);
  MeshType white = upload_mesh(white_cube);
  check(plain.colors == nullptr,
        "an uncoloured upload creates no colour buffer at all");
  check(white.colors != nullptr, "a coloured one does");
  Camera3D angled = cam;
  angled.position = {5, 4, 7};
  const RGBACapture plain_shot = render(angled, [&] {
    draw_mesh(plain, identity(), Color{200, 150, 90, 255});
  });
  const RGBACapture white_shot = render(angled, [&] {
    draw_mesh(white, identity(), Color{200, 150, 90, 255});
  });
  check(non_bg(plain_shot) > 5000, "the cube actually drew");
  check(plain_shot.pixels == white_shot.pixels,
        "uncoloured is byte-identical to white vertex colours under the same tint");
  unload_mesh(plain);
  unload_mesh(white);

  // --- A pile whose range shrinks ------------------------------------------
  CpuMesh pile;
  for (int i = 0; i < 4; i++) {
    const float x = -3.6f + i * 2.4f;
    const Color c[4] = {{230, 80, 60, 255}, {240, 190, 70, 255},
                        {90, 200, 120, 255}, {80, 140, 240, 255}};
    for (const Vector3Type v : {Vector3Type{x, -1.2f, 0}, {x + 1.8f, -1.2f, 0},
                                {x + 0.9f, 1.2f, 0}}) {
      pile.vertices.push_back(v);
      pile.colors.push_back(c[i]);
    }
  }
  MeshType pile_mesh = upload_mesh(pile);
  const auto draw_pile = [&](int n) {
    return render(cam, [&] {
      draw_mesh_triangles(pile_mesh, identity(), Color{255, 255, 255, 255}, n);
    });
  };
  const RGBACapture full = draw_pile(4), half = draw_pile(2);
  const RGBACapture none = draw_pile(0), clamped = draw_pile(99);
  printf("  pile pixels full %d half %d none %d\n", non_bg(full), non_bg(half),
         non_bg(none));
  check(at(full, cam, {4.5f, -0.6f, 0}).b > 180, "the fourth stone is there");
  check(at(half, cam, {4.5f, -0.6f, 0}).b < 60,
        "shrinking the range removes it without a re-upload");
  check(at(half, cam, {-2.7f, -0.6f, 0}).r > 180,
        "the first stone stays, because the range is a prefix");
  check(non_bg(half) * 2 > non_bg(full) * 0.8 && non_bg(half) < non_bg(full),
        "half the triangles is about half the pixels");
  check(non_bg(none) == 0, "zero triangles draws nothing");
  check(clamped.pixels == full.pixels, "a count past the mesh clamps");
  check(pile_mesh.vertexCount == 12 && pile_mesh.triangleCount == 4,
        "a partial draw puts the mesh's counts back");
  unload_mesh(pile_mesh);

  // --- Uploads that refuse ---------------------------------------------------
  CpuMesh mismatch = tri;
  mismatch.colors.pop_back();
  captured.clear();
  check(upload_mesh(mismatch).vertexCount == 0,
        "two colours for three vertices refuses");
  check(log_count("[ERROR] upload_mesh: 2 colours for 3 vertices") == 1,
        "and says the counts");
  CpuMesh stray = mesh_cube(1, 1, 1);
  stray.indices[0] = 9999;
  captured.clear();
  check(upload_mesh(stray).vertexCount == 0, "an index past the vertices refuses");

  CpuMesh big;
  big.vertices.assign(65537, Vector3Type{0, 0, 0});
  big.indices = {0, 1, 65536};
  captured.clear();
  check(upload_mesh(big).vertexCount == 0,
        "index 65536 refuses instead of narrowing to vertex 0");
  check(log_count("16-bit indices") == 1, "the error names raylib's cap");
  big.indices = {0, 1, 65535};
  MeshType at_cap = upload_mesh(big);
  check(at_cap.vertexCount == 65537 && at_cap.indices[2] == 65535,
        "65535 itself is fine, so the cap is the real one");
  unload_mesh(at_cap);
  CpuMesh big_flat;
  big_flat.vertices.assign(210000, Vector3Type{0, 0, 0});
  MeshType flat = upload_mesh(big_flat);
  check(flat.vertexCount == 210000 && flat.indices == nullptr,
        "the same geometry non-indexed has no cap");
  unload_mesh(flat);

  // Ray picking sees both shapes.
  const RayType ray{{0, 0, -10}, {0, 0, 1}};
  check(get_ray_collision_mesh(ray, tri, identity()).hit,
        "a non-indexed mesh is pickable, not just drawable");

  // --- The quarry ------------------------------------------------------------
  Camera3D view = cam;
  view.position = {0, 7.5f, 10.5f};
  view.target = {0, 0, -0.5f};
  CpuMesh coloured = quarry(true), bare = quarry(false);
  check(coloured.triangle_count() == 28 * 18 * 2,
        "one mesh holds the whole quarry");
  MeshType coloured_mesh = upload_mesh(coloured);
  MeshType bare_mesh = upload_mesh(bare);
  const RGBACapture after = render(view, [&] {
    draw_mesh(coloured_mesh, identity(), Color{255, 255, 255, 255});
  });
  const RGBACapture before = render(view, [&] {
    draw_mesh(bare_mesh, identity(), Color{170, 150, 120, 255});
  });
  // Distinct colours on screen is the honest measure of a gradient.
  const auto distinct = [](const RGBACapture &c) {
    std::vector<int> seen;
    for (size_t i = 0; i + 3 < c.pixels.size(); i += 4) {
      const int key = (c.pixels[i] >> 3) << 10 | (c.pixels[i + 1] >> 3) << 5 |
                      (c.pixels[i + 2] >> 3);
      if (std::find(seen.begin(), seen.end(), key) == seen.end())
        seen.push_back(key);
    }
    return (int)seen.size();
  };
  printf("  quarry pixels %d, distinct colours before %d after %d\n",
         non_bg(after), distinct(before), distinct(after));
  check(non_bg(after) > 20000, "the quarry covers the frame");
  check(distinct(before) <= 4, "one tint was one colour, however the hills run");
  check(distinct(after) > 60, "vertex colours put a real gradient on screen");
  write_shot(before, "before.png");
  write_shot(after, "after.png");
  unload_mesh(coloured_mesh);
  unload_mesh(bare_mesh);

  log_sink_fn = nullptr;
  graphics::shutdown();
  printf("cpu_mesh_colors_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

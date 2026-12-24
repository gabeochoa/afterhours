// mesh_decimate_test.cpp
// Clustering the real example models, and raycasting them. The numbers that
// matter are relationships rather than exact triangle counts, because a cell
// size is a taste call: a heavier cell must never come back with more
// triangles than a lighter one, the low model must still cover about what
// the full one covers, and unloading it must leave the source drawing with
// its textures intact.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/tools/mesh_decimate/mesh_decimate.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

// Covered pixels of one model from a fixed camera.
static int draw_covered(const raylib::Model &model, float distance = 11.f) {
  raylib::Camera3D cam{};
  cam.position = {distance * 0.45f, distance * 0.35f, distance * 0.8f};
  cam.target = {0, 2.4f, 0};
  cam.up = {0, 1, 0};
  cam.fovy = 45.f;
  cam.projection = raylib::CAMERA_PERSPECTIVE;
  raylib::RenderTexture2D rt = raylib::LoadRenderTexture(160, 160);
  raylib::BeginTextureMode(rt);
  raylib::ClearBackground({20, 30, 50, 255});
  raylib::BeginMode3D(cam);
  draw_model(model, {0, 0, 0}, 20.f, {1, 1, 1});
  raylib::EndMode3D();
  raylib::EndTextureMode();
  raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
  raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
  auto *px = static_cast<raylib::Color *>(img.data);
  int n = 0;
  for (int i = 0; i < 160 * 160; i++)
    n += std::abs(px[i].r - 20) + std::abs(px[i].g - 30) +
             std::abs(px[i].b - 50) >
         12;
  raylib::UnloadImage(img);
  raylib::UnloadRenderTexture(rt);
  return n;
}

// A model holding the meshes it is given, one default material between them.
static raylib::Model model_of(std::vector<raylib::Mesh> meshes) {
  raylib::Model model{};
  model.meshCount = static_cast<int>(meshes.size());
  model.meshes = static_cast<raylib::Mesh *>(
      std::calloc(meshes.size(), sizeof(raylib::Mesh)));
  model.meshMaterial =
      static_cast<int *>(std::calloc(meshes.size(), sizeof(int)));
  model.materialCount = 1;
  model.materials =
      static_cast<raylib::Material *>(std::calloc(1, sizeof(raylib::Material)));
  model.materials[0] = raylib::LoadMaterialDefault();
  for (size_t i = 0; i < meshes.size(); i++) model.meshes[i] = meshes[i];
  model.transform = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  return model;
}

static raylib::Mesh moved_cube(float size, Vector3Type centre) {
  raylib::Mesh mesh = raylib::GenMeshCube(size, size, size);
  for (int v = 0; v < mesh.vertexCount; v++) {
    mesh.vertices[v * 3] += centre.x;
    mesh.vertices[v * 3 + 1] += centre.y;
    mesh.vertices[v * 3 + 2] += centre.z;
  }
  raylib::rlUpdateVertexBuffer(mesh.vboId[0], mesh.vertices,
                                mesh.vertexCount * 3 * (int)sizeof(float), 0);
  return mesh;
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  if (!graphics::init(cfg)) {
    std::fprintf(stderr, "mesh_decimate_test: headless graphics init failed\n");
    return 1;
  }
  const std::string dir = AFTERHOURS_MODELS_DIR;

  // --- decimating the example models ---
  raylib::Model tree =
      raylib::LoadModel((dir + "/kaykit/Tree_3_C_Color1.gltf").c_str());
  raylib::Model arch = raylib::LoadModel((dir + "/kaykit/arch_gate.gltf").c_str());
  check(tree.meshCount > 0 && arch.meshCount == 3, "example models load");

  int full_px = draw_covered(tree);
  raylib::Model low = mesh_decimate::decimate_model(tree, 0.12f);
  raylib::Model heavy = mesh_decimate::decimate_model(tree, 0.35f);
  std::printf("  tree %d tris -> %d at 0.12, %d at 0.35; %d px -> %d px\n",
              model_triangle_count(tree), model_triangle_count(low),
              model_triangle_count(heavy), full_px, draw_covered(low));
  check(model_triangle_count(low) < model_triangle_count(tree) / 3,
        "the middle level sheds most of the tree's triangles");
  check(model_triangle_count(heavy) < model_triangle_count(low),
        "a heavier cell leaves fewer triangles");
  check(model_triangle_count(heavy) > 0, "the heavy level still exists");
  check(std::abs(draw_covered(low) - full_px) < full_px * 0.35,
        "the low tree covers about what the full tree covers");
  Bounds before = model_bounds(tree), after = model_bounds(low);
  check(after.size().y <= before.size().y + 0.001f &&
            after.size().y > before.size().y * 0.7f,
        "clustering keeps the model its own height, roughly");

  // Geometry a renderer can trust: indices in range, no triangle left with
  // two corners in one cluster, normals a renderer can light with.
  bool sound = true;
  for (int i = 0; i < low.meshCount; i++) {
    const raylib::Mesh &m = low.meshes[i];
    if (!m.indices || !m.normals || !m.texcoords || m.vaoId == 0) sound = false;
    for (int t = 0; t < m.triangleCount; t++) {
      int a = m.indices[t * 3], b = m.indices[t * 3 + 1], c = m.indices[t * 3 + 2];
      if (a >= m.vertexCount || b >= m.vertexCount || c >= m.vertexCount ||
          a == b || b == c || a == c)
        sound = false;
    }
    for (int v = 0; v < m.vertexCount; v++) {
      float len = std::sqrt(m.normals[v * 3] * m.normals[v * 3] +
                            m.normals[v * 3 + 1] * m.normals[v * 3 + 1] +
                            m.normals[v * 3 + 2] * m.normals[v * 3 + 2]);
      if (std::fabs(len - 1.f) > 0.001f) sound = false;
    }
  }
  check(sound, "low meshes are indexed, non-degenerate, lit and uploaded");

  // The regression the tool's check caught: the arch's thin meshes collapse
  // completely under a heavy cell, and the donor copied them whole, so its
  // heavy level (656 triangles) dwarfed its low one (194).
  raylib::Model arch_low = mesh_decimate::decimate_model(arch, 0.12f);
  raylib::Model arch_heavy = mesh_decimate::decimate_model(arch, 0.35f);
  std::printf("  arch %d tris -> %d at 0.12, %d at 0.35\n",
              model_triangle_count(arch), model_triangle_count(arch_low),
              model_triangle_count(arch_heavy));
  check(model_triangle_count(arch_heavy) < model_triangle_count(arch_low),
        "a thin model's heavy level is still its smallest");
  check(arch_heavy.meshCount == arch.meshCount &&
            arch_heavy.meshMaterial[2] == arch.meshMaterial[2],
        "meshes and their materials keep their places");

  // Ownership: the low model has its own material maps over shared textures,
  // so retinting it is local and unloading it leaves the source whole.
  {
    Color was = tree.materials[1].maps[raylib::MATERIAL_MAP_DIFFUSE].color;
    low.materials[1].maps[raylib::MATERIAL_MAP_DIFFUSE].color = {255, 0, 0, 255};
    Color now = tree.materials[1].maps[raylib::MATERIAL_MAP_DIFFUSE].color;
    check(now.r == was.r && now.g == was.g,
          "retinting the low model does not reach the source");
    check(low.materials[1].maps[raylib::MATERIAL_MAP_DIFFUSE].texture.id ==
              tree.materials[1].maps[raylib::MATERIAL_MAP_DIFFUSE].texture.id,
          "the low model shares the source's textures");
    mesh_decimate::unload_decimated_model(low);
    check(low.meshCount == 0, "unloading clears the low model");
    check(draw_covered(tree) == full_px,
          "the source still draws whole after the low model is freed");
  }

  // A copy, a skinned mesh, and an OBJ round trip.
  {
    raylib::Model copy = mesh_decimate::decimate_model(tree, 0.f);
    check(model_triangle_count(copy) == model_triangle_count(tree),
          "a zero cell copies the model");
    copy.meshes[0].vertices[0] += 100.f;
    check(std::fabs(tree.meshes[0].vertices[0]) < 50.f,
          "the copy owns its vertices");
    mesh_decimate::unload_decimated_model(copy);

    raylib::Mesh cone = raylib::GenMeshCone(1.f, 2.f, 24);
    cone.boneIds = static_cast<unsigned char *>(
        std::calloc(static_cast<size_t>(cone.vertexCount) * 4, 1));
    raylib::Mesh skinned = mesh_decimate::decimate_mesh(cone, 10.f);
    check(skinned.triangleCount == cone.triangleCount &&
              skinned.boneIds != nullptr,
          "a skinned mesh comes back whole, bones included");
    raylib::UnloadMesh(skinned);
    raylib::UnloadMesh(cone);

    std::string path =
        (std::filesystem::temp_directory_path() / "ah_decimate_test.obj").string();
    check(raylib::ExportMesh(heavy.meshes[0], path.c_str()),
          "a low mesh exports as OBJ");
    raylib::Model reloaded = raylib::LoadModel(path.c_str());
    check(reloaded.meshCount == 1 &&
              model_triangle_count(reloaded) == model_triangle_count(heavy),
          "the exported low mesh loads back with its triangles");
    raylib::UnloadModel(reloaded);
  }

  // --- raycast_model ---
  {
    // The far cube is mesh 0, so a loop that keeps its first hit instead of
    // its nearest answers with the wrong mesh and the wrong distance.
    raylib::Model two = model_of({moved_cube(2.f, {0, 0, -6}),
                                  moved_cube(2.f, {0, 0, 0})});
    MatrixType identity = model_transform({0, 0, 0}, 0.f, {1, 1, 1});
    ModelRayHit hit = raycast_model({{0, 0, 10}, {0, 0, -1}}, two, identity);
    check(hit.hit() && hit.mesh == 1, "the nearest mesh wins, not the first");
    check(std::fabs(hit.collision.distance - 9.f) < 0.001f &&
              std::fabs(hit.collision.point.z - 1.f) < 0.001f,
          "the hit lands on the near cube's front face");
    check(hit.collision.normal.z > 0.99f, "the normal faces the ray");

    check(!raycast_model({{5, 0, 10}, {0, 0, -1}}, two, identity).hit(),
          "a ray beside both cubes misses");
    check(!raycast_model({{0, 0, 10}, {0, 0, 1}}, two, identity).hit(),
          "a ray pointing away misses");
    ModelRayHit inside = raycast_model({{0, 0, 0}, {0, 0, -1}}, two, identity);
    std::printf("  from inside the near cube: hit %d mesh %d distance %.2f\n",
                (int)inside.hit(), inside.mesh,
                (double)inside.collision.distance);
    check(inside.mesh == 1 && std::fabs(inside.collision.distance - 1.f) < 0.001f &&
              inside.collision.normal.z < -0.99f,
          "triangles are double-sided, and the far wall's normal says so");

    // The copy's matrix is the batcher's matrix: moved and scaled, the near
    // cube's front face is where the draw would put it.
    MatrixType placed = model_transform({3, 2, 0}, 0.f, {2, 2, 2});
    ModelRayHit scaled = raycast_model({{3, 2, 10}, {0, 0, -1}}, two, placed);
    check(scaled.hit() && std::fabs(scaled.collision.distance - 8.f) < 0.001f,
          "the transform moves and scales the hit with the copy");

    // Meshes whose CPU vertices a game dropped are skipped, not crashed on.
    float *vertices = two.meshes[1].vertices;
    two.meshes[1].vertices = nullptr;
    ModelRayHit behind = raycast_model({{0, 0, 10}, {0, 0, -1}}, two, identity);
    check(behind.hit() && behind.mesh == 0,
          "a vertex-less mesh is skipped and the far cube answers");
    two.meshes[1].vertices = vertices;
    raylib::UnloadModel(two);
  }
  {
    // Real meshes, through several of them at once.
    MatrixType identity = model_transform({0, 0, 0}, 0.f, {1, 1, 1});
    ModelRayHit pillar =
        raycast_model({{-1.75f, 1.5f, 10}, {0, 0, -1}}, arch, identity);
    std::printf("  arch pillar: hit %d mesh %d distance %.2f\n",
                (int)pillar.hit(), pillar.mesh,
                (double)pillar.collision.distance);
    check(pillar.hit() && pillar.collision.distance > 8.f &&
              pillar.collision.distance < 11.f,
          "a ray at the arch's pillar hits stone");
    check(!raycast_model({{0, 40, 10}, {0, 0, -1}}, arch, identity).hit(),
          "a ray over the arch misses it");
    check(!raycast_model({{0, 1.5f, 10}, {0, 0, -1}}, arch, identity).hit(),
          "a ray through the gate opening passes through it");
    // The low level is a real collision proxy, not just a picture.
    check(raycast_model({{-1.75f, 1.5f, 10}, {0, 0, -1}}, arch_low, identity)
              .hit(),
          "the decimated arch still stops the same ray");
  }

  mesh_decimate::unload_decimated_model(heavy);
  mesh_decimate::unload_decimated_model(arch_low);
  mesh_decimate::unload_decimated_model(arch_heavy);
  raylib::UnloadModel(tree);
  raylib::UnloadModel(arch);
  graphics::shutdown();
  std::printf("mesh_decimate_test: %d/%d checks passed\n", checks_passed,
              checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

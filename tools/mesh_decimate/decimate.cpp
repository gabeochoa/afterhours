// decimate — write a low-detail copy of a model.
//
//   decimate <model> <out_prefix> [--cell-fraction 0.12]
//
// Writes one OBJ per mesh, <out_prefix>.obj for a single mesh and
// <out_prefix>_0.obj, _1.obj, ... otherwise, and prints what each mesh cost
// before and after. OBJ is what raylib can export, so the files carry
// positions, normals, UVs and indices but no material: a game that wants the
// low level textured keeps the mapping itself, and the printed material
// index says which of the source's materials each mesh wore. Decimating at
// load through mesh_decimate.h keeps the materials, and is the better path
// when the game can spare the milliseconds.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace raylib {
#include <raylib.h>
} // namespace raylib

#include <afterhours/ah.h>
#include "mesh_decimate.h"

using namespace afterhours;

int main(int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr,
                 "usage: decimate <model> <out_prefix> "
                 "[--cell-fraction 0.12]\n");
    return 2;
  }
  float cell_fraction = 0.12f; // cartographer's middle level
  for (int i = 3; i < argc; i++) {
    if (!std::strcmp(argv[i], "--cell-fraction") && i + 1 < argc)
      cell_fraction = static_cast<float>(std::atof(argv[++i]));
    else {
      std::fprintf(stderr, "decimate: unknown argument %s\n", argv[i]);
      return 2;
    }
  }
  if (!(cell_fraction > 0.f)) {
    std::fprintf(stderr, "decimate: --cell-fraction has to be positive\n");
    return 2;
  }

  raylib::SetTraceLogLevel(raylib::LOG_WARNING);
  raylib::SetConfigFlags(raylib::FLAG_WINDOW_HIDDEN);
  raylib::InitWindow(64, 64, "mesh_decimate");

  raylib::Model model = raylib::LoadModel(argv[1]);
  if (model.meshCount == 0) {
    std::fprintf(stderr, "decimate: failed to load %s\n", argv[1]);
    raylib::CloseWindow();
    return 1;
  }
  raylib::Model low = mesh_decimate::decimate_model(model, cell_fraction);

  std::printf("%s at a cell of %.3f of each mesh\n", argv[1],
              static_cast<double>(cell_fraction));
  std::printf("%-6s %-9s %10s %10s %10s %10s  %s\n", "mesh", "material",
              "tris", "low tris", "verts", "low verts", "file");
  bool ok = true;
  long before = 0, after = 0;
  for (int i = 0; i < low.meshCount; i++) {
    std::string path = argv[2];
    if (low.meshCount > 1) path += "_" + std::to_string(i);
    path += ".obj";
    // ExportMesh picks its format from the extension, and it writes the CPU
    // arrays, which decimation kept.
    bool wrote = raylib::ExportMesh(low.meshes[i], path.c_str());
    ok = ok && wrote;
    before += model.meshes[i].triangleCount;
    after += low.meshes[i].triangleCount;
    std::printf("%-6d %-9d %10d %10d %10d %10d  %s%s\n", i,
                low.meshMaterial[i], model.meshes[i].triangleCount,
                low.meshes[i].triangleCount, model.meshes[i].vertexCount,
                low.meshes[i].vertexCount, path.c_str(),
                wrote ? "" : "  FAILED TO WRITE");
  }
  if (before > 0)
    std::printf("%ld triangles -> %ld (%.0f%% of the original)\n", before,
                after, 100.0 * static_cast<double>(after) /
                           static_cast<double>(before));

  mesh_decimate::unload_decimated_model(low);
  raylib::UnloadModel(model);
  raylib::CloseWindow();
  return ok ? 0 : 1;
}

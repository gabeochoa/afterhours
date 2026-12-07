// Effect completion: typed uniforms (int/vec4/matrix/texture) with upload
// dedup, vs+fs and from-memory loads, GLSL #include expansion, and attrib
// locations. Raylib runs the full path headless; sokol's precompiled
// shaders fail closed on GLSL sources and vertex shaders instead of
// silently dropping them.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "../src/graphics.h"
#include "../src/plugins/effects.h"
#include "../src/plugins/math3d.h"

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

static const char *kFs = R"(#version 330
uniform vec4 tint;
uniform int mode;
uniform mat4 proj;
uniform sampler2D tex;
in vec2 fragTexCoord;
out vec4 finalColor;
void main() {
  vec4 c = texture(tex, fragTexCoord) * tint;
  if (mode == 1) c.rgb = c.bgr;
  finalColor = proj * c;
}
)";

static const char *kVs = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec4 vertexColor;
in float myWeight;
out vec2 fragTexCoord;
out vec4 fragColor;
uniform mat4 mvp;
void main() {
  fragTexCoord = vertexTexCoord;
  fragColor = vertexColor * myWeight;
  gl_Position = mvp * vec4(vertexPosition, 1.0);
}
)";

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");

  // Matrix compose utilities: pure CPU checks, backend-independent.
  {
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    MatrixType id = matrix_identity();
    check(id.m0 == 1.f && id.m5 == 1.f && id.m10 == 1.f && id.m15 == 1.f,
          "matrix_identity diagonal is one");
    check(id.m1 == 0.f && id.m4 == 0.f && id.m12 == 0.f && id.m3 == 0.f,
          "matrix_identity off-diagonal is zero");

    MatrixType t = matrix_compose({10.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
    Vector3Type p = transform_point(t, {1.f, 1.f, 1.f});
    check(near(p.x, 11) && near(p.y, 1) && near(p.z, 1),
          "translation compose moves a point");

    MatrixType sc = matrix_compose({0.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {2.f, 2.f, 2.f});
    Vector3Type q = transform_point(sc, {1.f, 1.f, 1.f});
    check(near(q.x, 2) && near(q.y, 2) && near(q.z, 2),
          "scale compose scales a point");

    MatrixType r = matrix_compose({0.f, 0.f, 0.f}, {0.f, 0.f, 90.f}, {1.f, 1.f, 1.f});
    Vector3Type v = transform_point(r, {1.f, 0.f, 0.f});
    check(near(v.x, 0) && near(v.y, 1) && near(v.z, 0),
          "90-degree Z compose rotates a point");

    MatrixType parent = matrix_compose({10.f, 0.f, 0.f}, {0.f, 0.f, 0.f}, {1.f, 1.f, 1.f});
    MatrixType local = matrix_compose({0.f, 2.f, 0.f}, {0.f, 0.f, 0.f}, {2.f, 2.f, 2.f});
    Vector3Type w = transform_point(matrix_multiply(local, parent), {1.f, 1.f, 1.f});
    check(near(w.x, 12) && near(w.y, 4) && near(w.z, 2),
          "local then parent transforms a point");
  }

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  cfg.title = "effect uniforms test";
  files::init("effect_uniforms_test");
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
  files::init("effect_uniforms_test");
  // Effects resolve resource paths through the files provider singleton,
  // which lives outside the frame's collection: load before begin_drawing,
  // as apps do at install time.

#ifdef AFTER_HOURS_SOKOL
  {
    auto e = effects::Effect::load_from_memory("mem", {"", kFs});
    check(!e.ok(), "sokol rejects GLSL from memory (precompiled only)");
    auto e2 = effects::Effect::load_files(
        "vs", effects::ShaderFiles{"x.vs", "blur.fs"});
    check(!e2.ok(), "sokol rejects vertex shaders instead of dropping them");
    auto blur = effects::Effect::load("blur");
    check(blur.ok(), "sokol builtin blur still loads by file");
    blur.set("direction", Vector2Type{0.1f, 0.f});
    blur.set("direction", Vector2Type{0.1f, 0.f});
    check(blur.upload_count == 1, "sokol vec2 upload dedups");
    blur.set_int("mode", 1);
    check(blur.upload_count == 2, "sokol int set counts one upload");
    blur.set_int("mode", 1);
    check(blur.upload_count == 2, "sokol int upload dedups");
  }
#else
  {
    auto e = effects::Effect::load_from_memory("mem", {kVs, kFs});
    check(e.ok(), "from-memory vs+fs loads");
    check(e.attrib_location("myWeight") >= 0, "custom attrib resolves");
    check(e.attrib_location("noSuchAttrib") == -1, "missing attrib is -1");

    e.set("tint", Vector4Type{1, 0, 0, 1});
    e.set("tint", Vector4Type{1, 0, 0, 1});
    check(e.upload_count == 1, "vec4 upload dedups");
    e.set("tint", Vector4Type{0, 1, 0, 1});
    check(e.upload_count == 2, "vec4 change uploads");

    e.set_int("mode", 1);
    e.set_int("mode", 1);
    check(e.upload_count == 3, "int upload dedups");
    e.set("mode", 1.0f); // float overload stays unambiguous
    check(e.upload_count == 4, "float set after int uploads as float");

    MatrixType ident{};
    ident.m0 = ident.m5 = ident.m10 = ident.m15 = 1.f;
    e.set("proj", ident);
    e.set("proj", ident);
    check(e.upload_count == 5, "matrix upload dedups");
    ident.m12 = 0.5f;
    e.set("proj", ident);
    check(e.upload_count == 6, "matrix change uploads");

    const unsigned char px[4] = {255, 255, 255, 255};
    TextureType tex = load_texture_from_rgba(px, 1, 1, 0);
    e.set_texture("tex", tex);
    e.set_texture("tex", tex);
    check(e.upload_count == 7, "texture upload dedups by id");

    e.set("tint", ColorType{255, 0, 0, 255});
    check(e.upload_count == 8, "color set routes through vec4 upload");

    // Draw with the effect so uniforms reach a real program.
    g::begin_drawing();
    {
      effects::Effect::Scope scope(e);
      draw_rectangle(RectangleType{0, 0, 10, 10}, ColorType{255, 255, 255, 255});
    }
    g::end_drawing();
    check(true, "scoped draw with custom shader runs");
  }

  // #include expansion across files, with cycle rejection.
  {
    const auto dir = std::filesystem::temp_directory_path() / "ah_effect_test";
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "common.glsl") << "vec3 pick() { return vec3(1.0); }\n";
    std::ofstream(dir / "main.fs") << "#version 330\n#include \"common.glsl\"\n"
                                      "out vec4 c;\nvoid main(){ c = vec4(pick(), 1.0); }\n";
    std::ofstream(dir / "cycle.fs") << "#version 330\n#include \"cycle.fs\"\n"
                                       "out vec4 c;\nvoid main(){ c = vec4(1.0); }\n";
    auto e = effects::Effect::load_files(
        "inc", effects::ShaderFiles{"", (dir / "main.fs").string()});
    check(e.ok(), "file load expands #include");
    auto bad = effects::Effect::load_files(
        "cyc", effects::ShaderFiles{"", (dir / "cycle.fs").string()});
    check(!bad.ok(), "include cycle fails closed");
    std::filesystem::remove_all(dir);
  }
#endif

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

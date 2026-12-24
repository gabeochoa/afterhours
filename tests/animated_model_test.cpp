// The repo has no animated model and cartographer's farmers carry a skin
// with zero clips, so this test writes its own tiny glTF: eleven bones, a
// box per bone, and wave and bow clips. Raylib loads and skins that for
// real, which keeps the crossfade check honest without vendoring an asset
// nobody can license.
#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>
#include <afterhours/src/plugins/animated_model.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static bool near(float a, float b, float eps = 0.03f) {
  return std::fabs(a - b) < eps;
}

namespace fixture {

struct Bone {
  const char *name;
  int parent;
  Vec3 local;
  Vec3 box_offset;
  Vec3 box_size;
  Color color;
};

inline std::vector<Bone> bones() {
  const Color shirt{180, 70, 55, 255}, skin{235, 190, 150, 255},
      trousers{60, 70, 100, 255};
  return {
      {"hips", -1, {0, 1.f, 0}, {0, .05f, 0}, {.36f, .24f, .2f}, trousers},
      {"torso", 0, {0, .25f, 0}, {0, .27f, 0}, {.42f, .55f, .22f}, shirt},
      {"head", 1, {0, .55f, 0}, {0, .18f, 0}, {.28f, .32f, .28f}, skin},
      {"arm_l", 1, {-.32f, .45f, 0}, {-.19f, 0, 0}, {.38f, .12f, .12f}, shirt},
      {"forearm_l", 3, {-.38f, 0, 0}, {-.17f, 0, 0}, {.34f, .1f, .1f}, skin},
      {"arm_r", 1, {.32f, .45f, 0}, {.19f, 0, 0}, {.38f, .12f, .12f}, shirt},
      {"forearm_r", 5, {.38f, 0, 0}, {.17f, 0, 0}, {.34f, .1f, .1f}, skin},
      {"leg_l", 0, {-.14f, -.05f, 0}, {0, -.22f, 0}, {.14f, .45f, .14f}, trousers},
      {"shin_l", 7, {0, -.45f, 0}, {0, -.22f, 0}, {.11f, .45f, .11f}, trousers},
      {"leg_r", 0, {.14f, -.05f, 0}, {0, -.22f, 0}, {.14f, .45f, .14f}, trousers},
      {"shin_r", 9, {0, -.45f, 0}, {0, -.22f, 0}, {.11f, .45f, .11f}, trousers},
  };
}

struct Builder {
  std::string buffer;
  std::vector<std::string> views;
  std::vector<std::string> accessors;

  template <typename T>
  int add(const std::vector<T> &data, const char *type, int component,
          const std::string &extra = "") {
    const std::size_t offset = buffer.size();
    buffer.append(reinterpret_cast<const char *>(data.data()),
                  data.size() * sizeof(T));
    while (buffer.size() % 4)
      buffer.push_back('\0');
    views.push_back(std::format(
        R"({{"buffer":0,"byteOffset":{},"byteLength":{}}})", offset,
        data.size() * sizeof(T)));
    const std::size_t per = type[0] == 'S' ? 1 : static_cast<std::size_t>(type[3] - '0');
    const std::size_t count =
        std::string_view(type) == "MAT4" ? data.size() / 16 : data.size() / per;
    accessors.push_back(std::format(
        R"({{"bufferView":{},"componentType":{},"count":{},"type":"{}"{}}})",
        views.size() - 1, component, count, type, extra));
    return static_cast<int>(accessors.size()) - 1;
  }
};

inline std::string join(const std::vector<std::string> &parts) {
  std::string out;
  for (const auto &part : parts)
    out += (out.empty() ? "" : ",") + part;
  return out;
}

inline std::vector<float> quat(Vec3 axis, float degrees) {
  const Quat q = quat_axis_angle(axis, degrees * DEG2RAD);
  return {q.x, q.y, q.z, q.w};
}

// Rotation-only tracks are all this figure needs: (bone, axis, degrees at
// start/middle/end).
inline std::string clip(Builder &b, const char *name, float duration,
                        const std::vector<std::tuple<int, Vec3, float>> &tracks) {
  std::vector<std::string> channels, samplers;
  for (auto [bone, axis, degrees] : tracks) {
    const int times = b.add<float>(
        {0.f, duration / 2, duration}, "SCALAR", 5126,
        std::format(R"(,"min":[0],"max":[{}])", duration));
    std::vector<float> rotations;
    for (float d : {0.f, degrees, 0.f}) {
      auto q = quat(axis, d);
      rotations.insert(rotations.end(), q.begin(), q.end());
    }
    const int values = b.add(rotations, "VEC4", 5126);
    samplers.push_back(std::format(
        R"({{"input":{},"output":{},"interpolation":"LINEAR"}})", times,
        values));
    channels.push_back(std::format(
        R"({{"sampler":{},"target":{{"node":{},"path":"rotation"}}}})",
        samplers.size() - 1, bone));
  }
  return std::format(R"({{"name":"{}","channels":[{}],"samplers":[{}]}})",
                     name, join(channels), join(samplers));
}

inline std::filesystem::path write() {
  const auto all = bones();
  std::vector<Vec3> world(all.size());
  for (std::size_t i = 0; i < all.size(); i++)
    world[i] = all[i].parent < 0
                   ? all[i].local
                   : vector3_add(world[all[i].parent], all[i].local);

  std::vector<float> positions, normals, weights, colors;
  std::vector<std::uint8_t> joints;
  std::vector<std::uint16_t> indices;
  const Vec3 face_normals[] = {{0, 0, 1}, {0, 0, -1}, {1, 0, 0},
                               {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}};
  const int corners[6][4][3] = {
      {{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}}, {{1,-1,-1},{-1,-1,-1},{-1,1,-1},{1,1,-1}},
      {{1,-1,1},{1,-1,-1},{1,1,-1},{1,1,1}}, {{-1,-1,-1},{-1,-1,1},{-1,1,1},{-1,1,-1}},
      {{-1,1,1},{1,1,1},{1,1,-1},{-1,1,-1}}, {{-1,-1,-1},{1,-1,-1},{1,-1,1},{-1,-1,1}}};
  for (std::size_t i = 0; i < all.size(); i++) {
    const Vec3 c = vector3_add(world[i], all[i].box_offset);
    for (int face = 0; face < 6; face++) {
      const auto base = static_cast<std::uint16_t>(positions.size() / 3);
      for (auto &q : corners[face]) {
        positions.insert(positions.end(),
                         {c.x + q[0] * all[i].box_size.x / 2,
                          c.y + q[1] * all[i].box_size.y / 2,
                          c.z + q[2] * all[i].box_size.z / 2});
        normals.insert(normals.end(), {face_normals[face].x,
                                       face_normals[face].y,
                                       face_normals[face].z});
        joints.insert(joints.end(),
                      {static_cast<std::uint8_t>(i), 0, 0, 0});
        weights.insert(weights.end(), {1.f, 0.f, 0.f, 0.f});
        colors.insert(colors.end(), {all[i].color.r / 255.f,
                                     all[i].color.g / 255.f,
                                     all[i].color.b / 255.f, 1.f});
      }
      indices.insert(indices.end(), {base, std::uint16_t(base + 1),
                                     std::uint16_t(base + 2), base,
                                     std::uint16_t(base + 2),
                                     std::uint16_t(base + 3)});
    }
  }

  Builder b;
  const int pos = b.add(positions, "VEC3", 5126,
                        R"(,"min":[-2,0,-1],"max":[2,3,1])");
  const int nor = b.add(normals, "VEC3", 5126);
  const int jnt = b.add(joints, "VEC4", 5121);
  const int wgt = b.add(weights, "VEC4", 5126);
  const int col = b.add(colors, "VEC4", 5126);
  const int idx = b.add(indices, "SCALAR", 5123);
  std::vector<float> inverse_bind;
  for (Vec3 w : world)
    inverse_bind.insert(inverse_bind.end(),
                        {1,0,0,0, 0,1,0,0, 0,0,1,0, -w.x,-w.y,-w.z,1});
  const int ibm = b.add(inverse_bind, "MAT4", 5126);
  const std::string wave = clip(b, "wave", 1.f,
      {{5, {0,0,1}, 115.f}, {6, {0,0,1}, 35.f}, {3, {0,0,1}, -15.f}});
  const std::string bow = clip(b, "bow", 1.2f,
      {{1, {1,0,0}, 55.f}, {2, {1,0,0}, -20.f}, {5, {1,0,0}, -40.f},
       {3, {1,0,0}, -40.f}});

  std::vector<std::string> nodes;
  for (std::size_t i = 0; i < all.size(); i++) {
    std::vector<std::string> children;
    for (std::size_t j = 0; j < all.size(); j++)
      if (all[j].parent == static_cast<int>(i))
        children.push_back(std::to_string(j));
    nodes.push_back(std::format(
        R"({{"name":"{}","translation":[{},{},{}]{}}})", all[i].name,
        all[i].local.x, all[i].local.y, all[i].local.z,
        children.empty() ? "" : std::format(R"(,"children":[{}])",
                                            join(children))));
  }
  nodes.push_back(R"({"name":"body","mesh":0,"skin":0})");
  std::string json = std::format(
      R"({{"asset":{{"version":"2.0"}},"scene":0,"scenes":[{{"nodes":[0,{}]}}],"nodes":[{}],)"
      R"("meshes":[{{"primitives":[{{"attributes":{{"POSITION":{},"NORMAL":{},"JOINTS_0":{},"WEIGHTS_0":{},"COLOR_0":{}}},"indices":{}}}]}}],)"
      R"("skins":[{{"joints":[0,1,2,3,4,5,6,7,8,9,10],"inverseBindMatrices":{},"skeleton":0}}],)"
      R"("animations":[{},{}],"buffers":[{{"byteLength":{}}}],"bufferViews":[{}],"accessors":[{}]}})",
      all.size(), join(nodes), pos, nor, jnt, wgt, col, idx, ibm, wave, bow,
      b.buffer.size(), join(b.views), join(b.accessors));
  while (json.size() % 4)
    json.push_back(' ');

  const auto path = std::filesystem::temp_directory_path() /
                    "afterhours_animated_model_test.glb";
  std::ofstream out(path, std::ios::binary);
  auto word = [&](std::uint32_t v) { out.write(
      reinterpret_cast<const char *>(&v), 4); };
  out << "glTF";
  word(2);
  word(static_cast<std::uint32_t>(12 + 8 + json.size() + 8 + b.buffer.size()));
  word(static_cast<std::uint32_t>(json.size()));
  out << "JSON" << json;
  word(static_cast<std::uint32_t>(b.buffer.size()));
  out.write("BIN\0", 4);
  out << b.buffer;
  return path;
}

} // namespace fixture

int main(int argc, char **argv) {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 960;
  cfg.height = 540;
  if (!graphics::init(cfg)) {
    std::fprintf(stderr, "headless graphics init failed\n");
    return 1;
  }
  const std::string path = fixture::write().string();

  AnimatedModel figure;
  check(figure.load(path), "generated glTF loads with clips");
  check(figure.clip_names() == std::vector<std::string>{"wave", "bow"},
        "clip names come back in file order");
  check(figure.bone_names().size() == 11 && figure.bone_names()[5] == "arm_r",
        "bone names come back");
  const auto wave = figure.clip("wave");
  check(wave && wave->frames > 30 && wave->duration > 0.8f &&
            wave->duration < 1.2f,
        "wave duration is frames at 60 fps");
  check(!figure.clip("dance"), "unknown clip has no info");
  check(!figure.play("dance") && figure.current_clip() == "wave",
        "unknown clip leaves playback alone");
  AnimatedModel missing;
  check(!missing.load("/nonexistent/figure.glb") && !missing.valid(),
        "missing file fails the load");

  // Poses: the arm starts out flat and is up by the middle of the wave.
  figure.play("wave");
  const Vec3 flat = figure.posed_bones().local[6].pos;
  figure.seek(0.5f);
  const Vec3 raised = figure.posed_bones().local[6].pos;
  check(near(flat.x, 0.70f) && near(flat.y, 1.70f), "bind-ish first frame");
  check(raised.y > 1.9f && raised.x < 0.2f, "forearm rises mid-wave");
  check(figure.model().meshes[0].animVertices != nullptr,
        "raylib skinned the mesh, not just the pose");
  // Between two of raylib's frames the pose moves, rather than stepping.
  figure.seek(10.f / 60.f);
  const Vec3 frame10 = figure.posed_bones().local[6].pos;
  figure.seek(10.5f / 60.f);
  const Vec3 between = figure.posed_bones().local[6].pos;
  figure.seek(11.f / 60.f);
  const Vec3 frame11 = figure.posed_bones().local[6].pos;
  check(near(between.y, (frame10.y + frame11.y) / 2, 0.01f) &&
            !near(between.y, frame10.y, 0.001f),
        "half a frame in is halfway between poses");

  figure.play("wave", {.speed = 2.f});
  figure.update(0.1f);
  check(near(figure.time(), 0.2f, 0.001f), "speed doubles the clock");
  figure.play("wave");
  figure.update(wave->duration + 0.1f);
  check(near(figure.time(), 0.1f, 0.001f) && figure.playing(),
        "looping clip wraps");
  figure.play("bow", {.loop = false});
  figure.update(10.f);
  check(figure.finished() && near(figure.time(), figure.clip("bow")->duration),
        "one-shot clip finishes and holds");
  const Vec3 held = figure.posed_bones().local[2].pos;
  figure.update(1.f);
  check(near(figure.posed_bones().local[2].pos.y, held.y, 0.001f),
        "finished clip stays put");
  figure.play("wave");
  figure.pause();
  figure.update(0.5f);
  check(figure.time() == 0.f, "pause holds the clock");

  // Crossfade midpoint must be the bone-by-bone midpoint of the two clips
  // at the times they had reached, which is what makes it a real blend.
  figure.play("wave");
  figure.seek(0.5f);
  figure.play("bow", {.start_time = 0.6f, .crossfade = 0.4f});
  check(figure.crossfade_weight() == 0.f &&
            near(figure.posed_bones().local[6].pos.y, raised.y, 0.01f),
        "fade starts exactly on the old clip");
  figure.update(0.2f);
  check(near(figure.crossfade_weight(), 0.5f, 0.001f), "fade is halfway");
  AnimatedModel pure_wave, pure_bow;
  pure_wave.load(path);
  pure_bow.load(path);
  pure_wave.play("wave");
  pure_wave.seek(0.7f); // 0.5 plus the 0.2 it kept playing through the fade
  pure_bow.play("bow");
  pure_bow.seek(0.8f);
  for (int bone : {2, 5, 6}) {
    const Vec3 got = figure.posed_bones().local[bone].pos;
    const Vec3 want = lerp(pure_wave.posed_bones().local[bone].pos,
                           pure_bow.posed_bones().local[bone].pos, 0.5f);
    check(near(got.x, want.x, 0.01f) && near(got.y, want.y, 0.01f) &&
              near(got.z, want.z, 0.01f),
          std::format("bone {} sits at the crossfade midpoint", bone));
  }
  figure.update(0.3f);
  check(figure.crossfade_weight() == 1.f && figure.current_clip() == "bow",
        "fade lands on the new clip");

  // The component and its update system.
  EntityCollection collection;
  Entity &entity = collection.createEntity();
  auto &animated = entity.addComponent<HasAnimatedModel>();
  check(animated.animator.load(path), "component loads its own model");
  AnimatedModelUpdateSystem{}.for_each_with(entity, animated, 0.25f);
  check(near(animated.animator.time(), 0.25f, 0.001f),
        "update system advances the component");

  // One frame holding five moments of the same figure.
  struct Moment {
    const char *label;
    std::function<void(AnimatedModel &)> pose;
  };
  const std::vector<Moment> moments = {
      {"wave 0.0s", [](AnimatedModel &m) { m.play("wave"); }},
      {"wave 0.25s", [](AnimatedModel &m) { m.play("wave"); m.seek(0.25f); }},
      {"wave 0.5s", [](AnimatedModel &m) { m.play("wave"); m.seek(0.5f); }},
      {"crossfade 50%", [](AnimatedModel &m) {
         m.play("wave");
         m.seek(0.5f);
         m.play("bow", {.start_time = 0.6f, .crossfade = 0.4f});
         m.update(0.2f);
       }},
      {"bow 0.6s", [](AnimatedModel &m) { m.play("bow"); m.seek(0.6f); }},
  };
  raylib::Camera3D camera{};
  camera.position = {0.f, 1.9f, 7.2f};
  camera.target = {0.f, 1.0f, 0.f};
  camera.up = {0.f, 1.f, 0.f};
  camera.fovy = 42.f;
  camera.projection = raylib::CAMERA_PERSPECTIVE;
  std::vector<Vector2Type> label_at;
  graphics::begin_frame();
  graphics::clear_background(Color{135, 190, 230, 255});
  raylib::BeginMode3D(camera);
  raylib::DrawPlane({0, 0, 0}, {14.f, 8.f}, {96, 140, 84, 255});
  raylib::DrawGrid(14, 1.f);
  for (std::size_t i = 0; i < moments.size(); i++) {
    const float x = -3.1f + 1.55f * static_cast<float>(i);
    moments[i].pose(figure);
    figure.draw({x, 0.f, 0.f}, -28.f, {1.f, 1.f, 1.f});
    label_at.push_back(raylib::GetWorldToScreenEx({x, -0.15f, 0.f}, camera,
                                                  960, 540));
  }
  raylib::EndMode3D();
  raylib::DrawText("AnimatedModel: generated glTF, raylib CPU skinning", 24,
                   20, 20, {30, 40, 55, 255});
  for (std::size_t i = 0; i < moments.size(); i++) {
    const int w = raylib::MeasureText(moments[i].label, 18);
    raylib::DrawText(moments[i].label,
                     static_cast<int>(label_at[i].x) - w / 2,
                     static_cast<int>(label_at[i].y) + 8, 18,
                     {25, 35, 30, 255});
  }
  graphics::end_frame();
  const auto capture =
      capture_render_texture_rgba(graphics::get_render_texture());
  check(capture.has_value(), "frame captures");
  if (capture) {
    for (std::size_t i = 0; i < moments.size(); i++) {
      int figure_pixels = 0;
      const int cx = static_cast<int>(label_at[i].x);
      for (int y = 60; y < 380; y++)
        for (int x = cx - 70; x < cx + 70; x++) {
          if (x < 0 || y < 0 || x >= capture->width || y >= capture->height)
            continue;
          const std::size_t p =
              (static_cast<std::size_t>(y) * capture->width + x) * 4;
          const bool sky = capture->pixels[p] == 135 &&
                           capture->pixels[p + 1] == 190;
          const bool ground = capture->pixels[p] == 96 &&
                              capture->pixels[p + 1] == 140;
          if (!sky && !ground)
            figure_pixels++;
        }
      check(figure_pixels > 800,
            std::format("{} draws a figure ({} px)", moments[i].label,
                        figure_pixels));
    }
  }
  if (argc > 2 && std::string(argv[1]) == "--shot")
    check(capture_render_texture(graphics::get_render_texture(), argv[2]),
          "screenshot writes");

  std::printf("%s: %d/%d checks passed\n", failures ? "FAIL" : "PASS",
              checks - failures, checks);
  return failures ? 1 : 0;
}

#pragma once

// Skinned models over raylib's ModelAnimation: load a model and its clips
// together, then play a clip by name with a speed, looping, and a crossfade
// from whatever is playing.
//
//   AnimatedModel farmer;
//   if (farmer.load("resources/farmer.glb")) farmer.play("idle");
//   farmer.update(dt);                 // advances and skins the mesh
//   farmer.play("wave", {.loop = false, .crossfade = 0.25f});
//   farmer.draw(pos, yaw_deg, {1, 1, 1});   // inside your 3D pass
//
// Raylib only, like models.h and skeletal.h: the header is empty elsewhere.
// Skinning is raylib's CPU UpdateModelAnimation, so every AnimatedModel owns
// its own copy of the model. Two farmers waving out of step are two loads.

#include "models.h"
#include "skeletal.h"

#ifdef AFTER_HOURS_USE_RAYLIB

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../ecs.h"

namespace afterhours {

struct AnimatedModel {
  struct ClipInfo {
    std::string name;
    int frames = 0;
    float duration = 0.f; // seconds, frames at the load-time fps
  };

  struct PlayOptions {
    float speed = 1.f;     // 2 is double time, negative plays backwards
    bool loop = true;
    float start_time = 0.f;
    float crossfade = 0.f; // seconds blending out of the previous clip
  };

  AnimatedModel() = default;
  ~AnimatedModel() { unload(); }
  AnimatedModel(const AnimatedModel &) = delete;
  AnimatedModel &operator=(const AnimatedModel &) = delete;

  AnimatedModel(AnimatedModel &&other) noexcept { *this = std::move(other); }

  AnimatedModel &operator=(AnimatedModel &&other) noexcept {
    if (this == &other)
      return *this;
    unload();
    model_value = other.model_value;
    clips = std::move(other.clips);
    fps = other.fps;
    current = other.current;
    previous = other.previous;
    fade_total = other.fade_total;
    fade_elapsed = other.fade_elapsed;
    playing_value = other.playing_value;
    pose = std::move(other.pose);
    other.model_value = {};
    other.current.reset();
    other.previous.reset();
    return *this;
  }

  // Raylib drops clip timing when it loads: ModelAnimation is frames with no
  // rate. Its glTF loader resamples at about 60 a second, which is the
  // default here; pass fps for files authored at another rate.
  bool load(const std::string &path, float clip_fps = 60.f) {
    unload();
    if (clip_fps <= 0.f)
      return false;
    fps = clip_fps;
    model_value = raylib::LoadModel(path.c_str());
    int count = 0;
    raylib::ModelAnimation *loaded =
        raylib::LoadModelAnimations(path.c_str(), &count);
    for (int i = 0; i < count; i++) {
      if (raylib::IsModelAnimationValid(model_value, loaded[i]))
        clips.push_back(loaded[i]);
      else
        raylib::UnloadModelAnimation(loaded[i]);
    }
    std::free(loaded);
    if (model_value.meshCount == 0 || model_value.boneCount == 0 ||
        clips.empty()) {
      unload();
      return false;
    }
    play(clips.front().name);
    return true;
  }

  void unload() {
    for (auto &clip : clips)
      raylib::UnloadModelAnimation(clip);
    clips.clear();
    if (model_value.meshCount > 0)
      raylib::UnloadModel(model_value);
    model_value = {};
    current.reset();
    previous.reset();
    pose.local.clear();
    playing_value = false;
  }

  [[nodiscard]] bool valid() const { return !clips.empty(); }

  [[nodiscard]] std::vector<std::string> clip_names() const {
    std::vector<std::string> out;
    for (const auto &clip : clips)
      out.emplace_back(clip.name);
    return out;
  }

  [[nodiscard]] std::optional<ClipInfo> clip(std::string_view name) const {
    const int i = find(name);
    if (i < 0)
      return std::nullopt;
    return ClipInfo{clips[i].name, clips[i].frameCount, duration_of(i)};
  }

  [[nodiscard]] std::vector<std::string> bone_names() const {
    std::vector<std::string> out;
    for (int i = 0; i < model_value.boneCount; i++)
      out.emplace_back(model_value.bones[i].name);
    return out;
  }

  // A name nobody loaded changes nothing and answers false, so a typo leaves
  // the character doing what it was doing instead of freezing in bind pose.
  bool play(std::string_view name) { return play(name, PlayOptions{}); }

  bool play(std::string_view name, PlayOptions options) {
    const int i = find(name);
    if (i < 0)
      return false;
    if (options.crossfade > 0.f && current) {
      previous = current;
      fade_total = options.crossfade;
      fade_elapsed = 0.f;
    } else {
      previous.reset();
      fade_total = 0.f;
    }
    current = Playback{i, 0.f, options.speed, options.loop};
    playing_value = true;
    current->time = wrap_or_clamp(*current, options.start_time);
    apply();
    return true;
  }

  void pause() { playing_value = false; }
  void resume() { playing_value = current.has_value(); }
  [[nodiscard]] bool playing() const { return playing_value; }

  // A clip that doesn't loop holds its last frame once it gets there.
  [[nodiscard]] bool finished() const {
    return current && !current->loop && !playing_value &&
           current->time >= duration_of(current->clip);
  }

  [[nodiscard]] std::string current_clip() const {
    return current ? clips[current->clip].name : "";
  }

  [[nodiscard]] float time() const { return current ? current->time : 0.f; }

  [[nodiscard]] float crossfade_weight() const {
    return previous && fade_total > 0.f
               ? std::clamp(fade_elapsed / fade_total, 0.f, 1.f)
               : 1.f;
  }

  bool seek(float seconds) {
    if (!current)
      return false;
    previous.reset();
    current->time = wrap_or_clamp(*current, seconds);
    apply();
    return true;
  }

  void update(float dt) {
    if (!current || !playing_value || dt == 0.f)
      return;
    advance(*current, dt);
    if (previous) {
      advance(*previous, dt); // the old clip keeps moving while it fades
      fade_elapsed += std::fabs(dt);
      if (fade_elapsed >= fade_total)
        previous.reset();
    }
    apply();
  }

  // The bone transforms last handed to raylib, in the space raylib loaded
  // them (model space for glTF). Useful for attaching a prop or drawing a
  // skeleton; skeletal::Pose so compute_world and friends take it as is.
  [[nodiscard]] const skeletal::Pose &posed_bones() const { return pose; }

  [[nodiscard]] ModelType &model() { return model_value; }
  [[nodiscard]] const ModelType &model() const { return model_value; }

  void draw(Vector3Type pos, float yaw_deg, Vector3Type scale,
            Color tint = {255, 255, 255, 255}) const {
    if (valid())
      draw_model(model_value, pos, yaw_deg, scale, tint);
  }

private:
  struct Playback {
    int clip = -1;
    float time = 0.f;
    float speed = 1.f;
    bool loop = true;
  };

  ModelType model_value{};
  std::vector<raylib::ModelAnimation> clips;
  float fps = 60.f;
  std::optional<Playback> current;
  std::optional<Playback> previous;
  float fade_total = 0.f;
  float fade_elapsed = 0.f;
  bool playing_value = false;
  skeletal::Pose pose;

  [[nodiscard]] int find(std::string_view name) const {
    for (int i = 0; i < static_cast<int>(clips.size()); i++)
      if (name == clips[i].name)
        return i;
    return -1;
  }

  [[nodiscard]] float duration_of(int i) const {
    return static_cast<float>(clips[i].frameCount) / fps;
  }

  [[nodiscard]] float wrap_or_clamp(const Playback &p, float t) const {
    const float duration = duration_of(p.clip);
    if (duration <= 0.f)
      return 0.f;
    if (!p.loop)
      return std::clamp(t, 0.f, duration);
    t = std::fmod(t, duration);
    return t < 0.f ? t + duration : t;
  }

  void advance(Playback &p, float dt) {
    const float next = p.time + dt * p.speed;
    p.time = wrap_or_clamp(p, next);
    if (&p == &*current && !p.loop &&
        (next >= duration_of(p.clip) || next <= 0.f) && p.speed != 0.f)
      playing_value = false;
  }

  // Raylib takes an integer frame, so smoothness has to happen here: blend
  // the two frames around the time, bone by bone, with skeletal's slerp.
  [[nodiscard]] skeletal::Pose pose_at(const Playback &p) const {
    const auto &clip = clips[p.clip];
    const float frame = p.time * fps;
    int a = static_cast<int>(std::floor(frame));
    const float f = frame - static_cast<float>(a);
    a = std::clamp(a, 0, clip.frameCount - 1);
    const int b = p.loop ? (a + 1) % clip.frameCount
                         : std::min(a + 1, clip.frameCount - 1);
    skeletal::Pose out;
    out.local.reserve(static_cast<std::size_t>(clip.boneCount));
    for (int i = 0; i < clip.boneCount; i++)
      out.local.push_back(blend(clip.framePoses[a][i], clip.framePoses[b][i], f));
    return out;
  }

  static TRS blend(const raylib::Transform &a, const raylib::Transform &b,
                   float f) {
    return {lerp(a.translation, b.translation, f),
            slerp(a.rotation, b.rotation, f), lerp(a.scale, b.scale, f)};
  }

  // A crossfade is the same blend one level up: pose both clips at their own
  // times, then mix every bone. Raylib gets the result as a one-frame
  // animation, so its skinning never knows two clips were involved.
  void apply() {
    if (!current)
      return;
    pose = pose_at(*current);
    if (previous) {
      const skeletal::Pose from = pose_at(*previous);
      const float f = crossfade_weight();
      const std::size_t bones = std::min(pose.local.size(), from.local.size());
      for (std::size_t i = 0; i < bones; i++)
        pose.local[i] = {lerp(from.local[i].pos, pose.local[i].pos, f),
                         slerp(from.local[i].rot, pose.local[i].rot, f),
                         lerp(from.local[i].scale, pose.local[i].scale, f)};
    }
    std::vector<raylib::Transform> frame;
    frame.reserve(pose.local.size());
    for (const TRS &bone : pose.local)
      frame.push_back({bone.pos, bone.rot, bone.scale});
    raylib::Transform *frames[] = {frame.data()};
    raylib::ModelAnimation one_frame = clips[current->clip];
    one_frame.frameCount = 1;
    one_frame.framePoses = frames;
    raylib::UpdateModelAnimation(model_value, one_frame, 0);
  }
};

struct HasAnimatedModel : BaseComponent {
  AnimatedModel animator;
  Vector3Type position{};
  float yaw_deg = 0.f;
  Vector3Type scale{1.f, 1.f, 1.f};

  void draw(Color tint = {255, 255, 255, 255}) const {
    animator.draw(position, yaw_deg, scale, tint);
  }
};

// Drawing stays with the game, because only it knows when its 3D pass is
// open. This just keeps every character's clock moving.
struct AnimatedModelUpdateSystem : System<HasAnimatedModel> {
  void for_each_with(Entity &, HasAnimatedModel &animated, float dt) override {
    animated.animator.update(dt);
  }
};

} // namespace afterhours

#endif // AFTER_HOURS_USE_RAYLIB

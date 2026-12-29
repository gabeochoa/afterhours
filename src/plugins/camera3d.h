#pragma once

// A 3D camera a game can keep, rather than rebuild every frame.
//
// camera.h wraps Camera2D, so a perspective game got nothing from the
// plugin and hand-rolled its state: a fixed camera in toss's case, with a
// boot-time roll and a thud applied per frame. This is that much and no
// more. There's a rest camera, an optional subject it trails behind, two
// decaying impulses, a roll, and hooks for whatever a game invents next.
// No input, no collision, no orbit controls; update_camera in
// drawing_helpers_3d.h already covers driving a camera by hand.
//
// The one rule worth knowing is that nothing transient accumulates. Each
// update() starts from the rest camera, applies roll, shake, thud and the
// hooks to a fresh copy, and keeps only the rest camera's own movement. A
// hook that adds a metre to x therefore adds a metre, not a metre a frame.
//
// Label culling isn't here, and neither are const cameras. Those arrived
// in the same gap entry and belong to world_label.h and the backends.

#include <cmath>
#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

#include "../drawing_helpers_3d.h"
#include "../ecs.h"
#include "../plugin.h"

namespace afterhours {

struct Camera3DFrame {
  float dt = 0.f;
  float elapsed = 0.f; // seconds of update() so far, this frame included
};

struct Camera3DRig {
  using Adjustment = std::function<void(Camera3D &, const Camera3DFrame &)>;

  Camera3DRig() = default;
  explicit Camera3DRig(Camera3D rest) : rest_camera(rest), resolved_camera(rest) {}

  // --- the rest camera ---------------------------------------------------

  [[nodiscard]] const Camera3D &rest() const { return rest_camera; }
  // What to draw with: the last update()'s result, or the rest camera if
  // no frame has run yet.
  [[nodiscard]] const Camera3D &camera() const { return resolved_camera; }

  void set_rest(Camera3D rest) {
    rest_camera = rest;
    resolved_camera = rest;
    tracking_active = false;
  }

  // Degrees the camera's up vector leans toward its right. This one stays
  // put until the game changes it, which is what a boot-time roll that
  // eases out over the first second wants to write from a hook or a timer.
  float roll_degrees = 0.f;

  // --- following and gliding ---------------------------------------------

  // Trail a subject. Call this whenever the subject moves, every frame if
  // it moves every frame: it only moves the destination, and update()
  // closes the gap. rate is an exponential approach in units of 1/seconds,
  // so the remaining lag after t seconds is exp(-rate*t) of what it was,
  // whatever the frame rate. A rate of 0 or less means no lag at all.
  void follow(Vector3Type subject, Vector3Type offset, float rate,
              Vector3Type look_offset = {0.f, 0.f, 0.f}) {
    desired_camera = rest_camera;
    desired_camera.position = detail_3d::v3_add(subject, offset);
    desired_camera.target = detail_3d::v3_add(subject, look_offset);
    follow_rate = rate;
    tracking_active = true;
  }

  // The same approach toward a whole camera, field of view included, for
  // moving between two framed shots. Projection switches immediately,
  // because there's no sensible halfway between perspective and
  // orthographic.
  void glide_to(Camera3D destination, float rate) {
    desired_camera = destination;
    rest_camera.projection = destination.projection;
    follow_rate = rate;
    tracking_active = true;
  }

  void stop_tracking() { tracking_active = false; }
  [[nodiscard]] bool tracking() const { return tracking_active; }

  void snap() {
    if (!tracking_active)
      return;
    rest_camera = desired_camera;
    resolved_camera = rest_camera;
  }

  // How far behind the destination the rest camera still is, in world
  // units. Games ask this to know when a move has settled.
  [[nodiscard]] float lag() const {
    return tracking_active ? detail_3d::v3_len(
                           detail_3d::v3_sub(desired_camera.position, rest_camera.position))
                     : 0.f;
  }

  // --- impulses ----------------------------------------------------------

  // A decaying shake, in world units. It's three sines rather than noise
  // on purpose: the same impulse produces the same frames on every run and
  // every machine, which e2e screenshots and replays both need. The offset
  // translates position and target together, so the framing shifts without
  // the camera swinging to a new direction.
  void shake(float amplitude, float decay = 6.f) {
    if (!usable(amplitude, decay))
      return;
    shake_amplitude_ = shake_amount() + amplitude;
    shake_decay_ = decay;
    shake_time_ = 0.f;
  }

  // A ball landing, rather than an explosion: one vertical dip that rings
  // out. The offset starts at -amplitude and crosses zero as it decays, so
  // the first frame is the hit itself.
  void thud(float amplitude, float decay = 7.f, float frequency = 16.f) {
    if (!usable(amplitude, decay) || !std::isfinite(frequency))
      return;
    thud_amplitude_ = thud_amount() + amplitude;
    thud_decay_ = decay;
    thud_frequency_ = frequency;
    thud_time_ = 0.f;
  }

  // The envelopes, before any sine is applied. Both read exactly 0 once
  // they've rung out, rather than trailing off forever at 1e-9.
  [[nodiscard]] float shake_amount() const {
    return envelope(shake_amplitude_, shake_decay_, shake_time_);
  }
  [[nodiscard]] float thud_amount() const {
    return envelope(thud_amplitude_, thud_decay_, thud_time_);
  }
  [[nodiscard]] bool settling() const {
    return shake_amount() > 0.f || thud_amount() > 0.f;
  }
  void calm() {
    shake_amplitude_ = thud_amplitude_ = 0.f;
  }

  // --- hooks -------------------------------------------------------------

  // Per-frame adjustments, run in the order they were added, after
  // everything above. Each one sees a fresh copy of the frame's camera.
  std::size_t on_frame(Adjustment adjustment) {
    const std::size_t id = next_hook_++;
    hooks.emplace_back(id, std::move(adjustment));
    return id;
  }
  bool remove_hook(std::size_t id) {
    for (auto it = hooks.begin(); it != hooks.end(); ++it)
      if (it->first == id) {
        hooks.erase(it);
        return true;
      }
    return false;
  }
  void clear_hooks() { hooks.clear(); }
  [[nodiscard]] std::size_t hook_count() const { return hooks.size(); }

  // --- the frame ---------------------------------------------------------

  const Camera3D &update(float dt) {
    if (!(dt > 0.f) || !std::isfinite(dt))
      dt = 0.f;
    elapsed_seconds += dt;

    if (tracking_active) {
      if (follow_rate <= 0.f) {
        rest_camera = desired_camera;
      } else if (dt > 0.f) {
        const float k = 1.f - std::exp(-follow_rate * dt);
        rest_camera.position = approach(rest_camera.position, desired_camera.position, k);
        rest_camera.target = approach(rest_camera.target, desired_camera.target, k);
        rest_camera.up = approach(rest_camera.up, desired_camera.up, k);
        rest_camera.fovy += (desired_camera.fovy - rest_camera.fovy) * k;
      }
    }
    shake_time_ += dt;
    thud_time_ += dt;

    resolved_camera = rest_camera;
    resolved_camera.up = rolled_up(resolved_camera, roll_degrees);
    const Vector3Type offset =
        detail_3d::v3_add(shake_offset(), {0.f, thud_offset(), 0.f});
    resolved_camera.position = detail_3d::v3_add(resolved_camera.position, offset);
    resolved_camera.target = detail_3d::v3_add(resolved_camera.target, offset);

    const Camera3DFrame frame{dt, elapsed_seconds};
    for (const auto &[id, adjustment] : hooks)
      if (adjustment)
        adjustment(resolved_camera, frame);
    return resolved_camera;
  }

  [[nodiscard]] float elapsed() const { return elapsed_seconds; }

private:
  static bool usable(float amplitude, float decay) {
    return amplitude > 0.f && decay >= 0.f && std::isfinite(amplitude) &&
           std::isfinite(decay);
  }
  static float envelope(float amplitude, float decay, float time) {
    if (amplitude <= 0.f)
      return 0.f;
    const float amount = amplitude * std::exp(-decay * time);
    return amount < 1e-4f ? 0.f : amount;
  }
  static Vector3Type approach(Vector3Type from, Vector3Type to, float k) {
    return detail_3d::v3_add(
        from, detail_3d::v3_scale(detail_3d::v3_sub(to, from), k));
  }
  static Vector3Type rolled_up(const Camera3D &cam, float degrees) {
    if (degrees == 0.f || !std::isfinite(degrees))
      return cam.up;
    const auto basis = detail_3d::cam_basis(cam);
    if (!basis.valid)
      return cam.up;
    const float angle = degrees * DEG2RAD;
    return detail_3d::v3_add(detail_3d::v3_scale(basis.up, std::cos(angle)),
                             detail_3d::v3_scale(basis.right, std::sin(angle)));
  }
  [[nodiscard]] Vector3Type shake_offset() const {
    const float amount = shake_amount();
    if (amount == 0.f)
      return {0.f, 0.f, 0.f};
    const float t = shake_time_;
    return {amount * std::sin(47.f * t), amount * std::sin(39.f * t + 1.7f),
            amount * std::sin(53.f * t + 4.1f)};
  }
  [[nodiscard]] float thud_offset() const {
    const float amount = thud_amount();
    return amount == 0.f ? 0.f
                         : -amount * std::cos(thud_frequency_ * thud_time_);
  }

  Camera3D rest_camera{{0.f, 2.f, 10.f}, {0.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, 45.f,
                 camera::PERSPECTIVE};
  Camera3D resolved_camera = rest_camera;
  Camera3D desired_camera = rest_camera;
  bool tracking_active = false;
  float follow_rate = 0.f;
  float shake_amplitude_ = 0.f, shake_decay_ = 6.f, shake_time_ = 0.f;
  float thud_amplitude_ = 0.f, thud_decay_ = 7.f, thud_time_ = 0.f;
  float thud_frequency_ = 16.f;
  float elapsed_seconds = 0.f;
  std::vector<std::pair<std::size_t, Adjustment>> hooks;
  std::size_t next_hook_ = 1;
};

struct HasCamera3D : BaseComponent {
  Camera3DRig rig;
  HasCamera3D() = default;
  explicit HasCamera3D(Camera3D rest) : rig(rest) {}
};

struct UpdateCamera3D : System<HasCamera3D> {
  void for_each_with(Entity &, HasCamera3D &cam, float dt) override {
    cam.rig.update(dt);
  }
};

// Optional, matching the 2D plugin's begin/end pair. Games that draw
// several passes usually want to call begin_3d themselves.
struct BeginCamera3DMode : System<HasCamera3D> {
  void once(float) const override {
    if (auto *cam = EntityHelper::get_singleton_cmp<HasCamera3D>()) {
      Camera3D resolved = cam->rig.camera();
      begin_3d(resolved);
    }
  }
};
struct EndCamera3DMode : System<HasCamera3D> {
  void once(float) const override {
    if (EntityHelper::get_singleton_cmp<HasCamera3D>())
      end_3d();
  }
};

struct Camera3DPlugin {
  Camera3D initial{{0.f, 2.f, 10.f}, {0.f, 0.f, 0.f}, {0.f, 1.f, 0.f},
                   45.f, camera::PERSPECTIVE};
  bool with_begin_end = false;

  void install(PluginContext &ctx) const {
    const bool existed = ctx.collection.has_singleton<HasCamera3D>();
    auto &cam = ctx.ensure_singleton<HasCamera3D>(initial);
    if (!existed)
      cam.rig.set_rest(initial);
    ctx.add_system(Stage::PostUpdate, std::make_unique<UpdateCamera3D>());
    if (with_begin_end) {
      ctx.add_system(Stage::PreRender,
                     std::make_unique<BeginCamera3DMode>());
      ctx.add_system(Stage::OverlayRender,
                     std::make_unique<EndCamera3DMode>());
    }
  }
};
static_assert(InstallablePlugin<Camera3DPlugin>);

} // namespace afterhours

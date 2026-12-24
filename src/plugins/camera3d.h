#pragma once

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

// Transients never accumulate: each update starts from the rest camera.
struct Camera3DRig {
  using Adjustment = std::function<void(Camera3D &, const Camera3DFrame &)>;

  Camera3DRig() = default;
  explicit Camera3DRig(Camera3D rest) : rest_(rest), resolved_(rest) {}

  [[nodiscard]] const Camera3D &rest() const { return rest_; }
  [[nodiscard]] const Camera3D &camera() const { return resolved_; }

  void set_rest(Camera3D rest) {
    rest_ = rest;
    resolved_ = rest;
    tracking_ = false;
  }

  float roll_degrees = 0.f;

  // rate is 1/seconds (lag exp(-rate*t)); <=0 snaps.
  void follow(Vector3Type subject, Vector3Type offset, float rate,
              Vector3Type look_offset = {0.f, 0.f, 0.f}) {
    desired_ = rest_;
    desired_.position = detail_3d::v3_add(subject, offset);
    desired_.target = detail_3d::v3_add(subject, look_offset);
    rate_ = rate;
    tracking_ = true;
  }

  void glide_to(Camera3D destination, float rate) {
    desired_ = destination;
    rest_.projection = destination.projection;
    rate_ = rate;
    tracking_ = true;
  }

  void stop_tracking() { tracking_ = false; }
  [[nodiscard]] bool tracking() const { return tracking_; }

  void snap() {
    if (!tracking_)
      return;
    rest_ = desired_;
    resolved_ = rest_;
  }

  [[nodiscard]] float lag() const {
    return tracking_ ? detail_3d::v3_len(
                           detail_3d::v3_sub(desired_.position, rest_.position))
                     : 0.f;
  }

  // Deterministic sines, so replays match.
  void shake(float amplitude, float decay = 6.f) {
    if (!usable(amplitude, decay))
      return;
    shake_amplitude_ = shake_amount() + amplitude;
    shake_decay_ = decay;
    shake_time_ = 0.f;
  }

  void thud(float amplitude, float decay = 7.f, float frequency = 16.f) {
    if (!usable(amplitude, decay) || !std::isfinite(frequency))
      return;
    thud_amplitude_ = thud_amount() + amplitude;
    thud_decay_ = decay;
    thud_frequency_ = frequency;
    thud_time_ = 0.f;
  }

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

  std::size_t on_frame(Adjustment adjustment) {
    const std::size_t id = next_hook_++;
    hooks_.emplace_back(id, std::move(adjustment));
    return id;
  }
  bool remove_hook(std::size_t id) {
    return std::erase_if(hooks_,
                         [&](const auto &h) { return h.first == id; }) > 0;
  }
  void clear_hooks() { hooks_.clear(); }
  [[nodiscard]] std::size_t hook_count() const { return hooks_.size(); }

  const Camera3D &update(float dt) {
    if (!(dt > 0.f) || !std::isfinite(dt))
      dt = 0.f;
    elapsed_ += dt;

    if (tracking_) {
      if (rate_ <= 0.f) {
        rest_ = desired_;
      } else if (dt > 0.f) {
        const float k = 1.f - std::exp(-rate_ * dt);
        rest_.position = approach(rest_.position, desired_.position, k);
        rest_.target = approach(rest_.target, desired_.target, k);
        rest_.up = approach(rest_.up, desired_.up, k);
        rest_.fovy += (desired_.fovy - rest_.fovy) * k;
      }
    }
    shake_time_ += dt;
    thud_time_ += dt;

    resolved_ = rest_;
    resolved_.up = rolled_up(resolved_, roll_degrees);
    const Vector3Type offset =
        detail_3d::v3_add(shake_offset(), {0.f, thud_offset(), 0.f});
    resolved_.position = detail_3d::v3_add(resolved_.position, offset);
    resolved_.target = detail_3d::v3_add(resolved_.target, offset);

    const Camera3DFrame frame{dt, elapsed_};
    for (const auto &[id, adjustment] : hooks_)
      if (adjustment)
        adjustment(resolved_, frame);
    return resolved_;
  }

  [[nodiscard]] float elapsed() const { return elapsed_; }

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

  Camera3D rest_{{0.f, 2.f, 10.f}, {0.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, 45.f,
                 camera::PERSPECTIVE};
  Camera3D resolved_ = rest_;
  Camera3D desired_ = rest_;
  bool tracking_ = false;
  float rate_ = 0.f;
  float shake_amplitude_ = 0.f, shake_decay_ = 6.f, shake_time_ = 0.f;
  float thud_amplitude_ = 0.f, thud_decay_ = 7.f, thud_time_ = 0.f;
  float thud_frequency_ = 16.f;
  float elapsed_ = 0.f;
  std::vector<std::pair<std::size_t, Adjustment>> hooks_;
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

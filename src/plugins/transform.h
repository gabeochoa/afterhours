#pragma once

// 2D and 3D are separate: degrees about the screen normal (Pose2D) against a
// quaternion (TRS). Velocity is separate so movers do not iterate scenery.
// One Euler step, a previous position, and interpolation; not a physics engine.

#include <algorithm>
#include <cmath>

#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../plugin.h"
#include "attachment.h"
#include "math3d.h"

namespace afterhours {

struct Transform : BaseComponent {
  Vector2Type position{0.f, 0.f};
  // Before the last step: swept collision and interpolation need both ends.
  Vector2Type prev{0.f, 0.f};
  Vector2Type size{0.f, 0.f};
  Vector2Type scale{1.f, 1.f};
  float angle_deg = 0.f;
  float angle_prev = 0.f;

  Transform() = default;
  Transform(Vector2Type pos, Vector2Type size_ = {0.f, 0.f})
      : position(pos), prev(pos), size(size_) {}
  explicit Transform(RectangleType rect)
      : position{rect.x, rect.y},
        prev{rect.x, rect.y},
        size{rect.width, rect.height} {}

  [[nodiscard]] RectangleType rect() const {
    return {position.x, position.y, size.x, size.y};
  }
  [[nodiscard]] Vector2Type center() const {
    return {position.x + size.x * 0.5f, position.y + size.y * 0.5f};
  }
  [[nodiscard]] Pose2D pose() const {
    return {position.x, position.y, angle_deg};
  }

  // Plain assignment would leave prev behind and sweep across the map.
  void teleport(Vector2Type to) {
    position = to;
    prev = to;
  }
  void teleport(Pose2D to) {
    teleport(Vector2Type{to.x, to.y});
    angle_deg = to.angle_deg;
    angle_prev = to.angle_deg;
  }

  // Alpha clamps; the angle takes the short way and is not normalised.
  [[nodiscard]] Vector2Type interpolated_position(float alpha) const {
    const float a = std::clamp(alpha, 0.f, 1.f);
    return {prev.x + (position.x - prev.x) * a,
            prev.y + (position.y - prev.y) * a};
  }
  [[nodiscard]] float interpolated_angle_deg(float alpha) const {
    const float a = std::clamp(alpha, 0.f, 1.f);
    float delta = std::fmod(angle_deg - angle_prev, 360.f);
    if (delta > 180.f) delta -= 360.f;
    if (delta < -180.f) delta += 360.f;
    return angle_prev + delta * a;
  }
  [[nodiscard]] Pose2D interpolated_pose(float alpha) const {
    const Vector2Type p = interpolated_position(alpha);
    return {p.x, p.y, interpolated_angle_deg(alpha)};
  }
};

struct HasVelocity : BaseComponent {
  Vector2Type velocity{0.f, 0.f};
  float angular_velocity_deg = 0.f;

  HasVelocity() = default;
  explicit HasVelocity(Vector2Type v) : velocity(v) {}
  [[nodiscard]] float speed() const {
    return std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
  }
};

struct Transform3D : BaseComponent {
  Vector3Type position{0.f, 0.f, 0.f};
  Vector3Type prev{0.f, 0.f, 0.f};
  Vector3Type size{0.f, 0.f, 0.f};
  Vector3Type scale{1.f, 1.f, 1.f};
  Quat rotation{0.f, 0.f, 0.f, 1.f};
  Quat rotation_prev{0.f, 0.f, 0.f, 1.f};

  Transform3D() = default;
  Transform3D(Vector3Type pos, Vector3Type size_ = {0.f, 0.f, 0.f})
      : position(pos), prev(pos), size(size_) {}

  [[nodiscard]] TRS trs() const { return {position, rotation, scale}; }
  [[nodiscard]] TRS interpolated_trs(float alpha) const {
    const float a = std::clamp(alpha, 0.f, 1.f);
    return {{prev.x + (position.x - prev.x) * a,
             prev.y + (position.y - prev.y) * a,
             prev.z + (position.z - prev.z) * a},
            slerp(rotation_prev, rotation, a),
            scale};
  }
  void teleport(Vector3Type to) {
    position = to;
    prev = to;
  }
  void teleport(const TRS &to) {
    teleport(to.pos);
    rotation = to.rot;
    rotation_prev = to.rot;
    scale = to.scale;
  }
};

struct HasVelocity3D : BaseComponent {
  Vector3Type velocity{0.f, 0.f, 0.f};
  // Radians a second about world axes; 2D is degrees, as Pose2D is.
  Vector3Type angular_velocity{0.f, 0.f, 0.f};

  HasVelocity3D() = default;
  explicit HasVelocity3D(Vector3Type v) : velocity(v) {}
  [[nodiscard]] float speed() const {
    return std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y +
                     velocity.z * velocity.z);
  }
};

namespace transform {

// dt <= 0 does nothing, so a paused frame keeps the collision segment.
inline void step(Transform &t, const HasVelocity &v, float dt) {
  if (dt <= 0.f) return;
  t.prev = t.position;
  t.angle_prev = t.angle_deg;
  t.position = {t.position.x + v.velocity.x * dt,
                t.position.y + v.velocity.y * dt};
  t.angle_deg += v.angular_velocity_deg * dt;
}

inline void step(Transform3D &t, const HasVelocity3D &v, float dt) {
  if (dt <= 0.f) return;
  t.prev = t.position;
  t.rotation_prev = t.rotation;
  t.position = {t.position.x + v.velocity.x * dt,
                t.position.y + v.velocity.y * dt,
                t.position.z + v.velocity.z * dt};
  const float rate = std::sqrt(v.angular_velocity.x * v.angular_velocity.x +
                               v.angular_velocity.y * v.angular_velocity.y +
                               v.angular_velocity.z * v.angular_velocity.z);
  if (rate > 0.f) {
    const Vector3Type axis{v.angular_velocity.x / rate,
                           v.angular_velocity.y / rate,
                           v.angular_velocity.z / rate};
    t.rotation = quaternion_normalize(quaternion_multiply(
        quaternion_from_axis_angle(axis, rate * dt), t.rotation));
  }
}

struct Integrate : System<Transform, HasVelocity> {
  void for_each_with(Entity &, Transform &t, HasVelocity &v, float dt) override {
    step(t, v, dt);
  }
};

struct Integrate3D : System<Transform3D, HasVelocity3D> {
  void for_each_with(Entity &, Transform3D &t, HasVelocity3D &v,
                     float dt) override {
    step(t, v, dt);
  }
};

}

// Nothing installs it for you; the components work without the systems.
struct TransformPlugin {
  bool integrate_2d = true;
  bool integrate_3d = false;

  void install(PluginContext &ctx) const {
    if (integrate_2d)
      ctx.add_system(Stage::Update, std::make_unique<transform::Integrate>());
    if (integrate_3d)
      ctx.add_system(Stage::Update, std::make_unique<transform::Integrate3D>());
  }
};
static_assert(InstallablePlugin<TransformPlugin>);

}

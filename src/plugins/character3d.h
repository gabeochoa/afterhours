#pragma once

#include <algorithm>
#include <cmath>
#include <functional>

#include "heightfield.h"

namespace afterhours {

// Slope contact policy: slide, never stick. On ground steeper than
// max_slope_deg the motor is not grounded: uphill movement (wish or slide)
// into unwalkable ground is refused, downhill movement is allowed, and
// contact accelerates a downhill slide instead of pinning the motor in
// place. Walkable ground grounds the motor and clears the slide.
struct CharacterMotor {
  Vector3Type position{};
  Vector3Type velocity{};
  bool grounded = false;
  Vector3Type ground_normal{0.f, 1.f, 0.f};
  float max_slope_deg = 50.f;
  float step_height = 0.55f;
  float snap_distance = 0.6f;
  float gravity = -30.f;
  float ground_stick = 2.f;
  float max_slide_speed = 12.f;

  void update(float dt, Vector3Type wish_dir, float speed,
              const HeightSampler &sample) {
    if (!sample) return;
    update_ground(dt, wish_dir, speed, [&](float x, float z) {
      return sample_ground(sample, x, z, max_slope_deg);
    });
  }

  void update(float dt, Vector3Type wish_dir, float speed,
              const Heightfield &field) {
    update_ground(dt, wish_dir, speed, [&](float x, float z) {
      return sample_ground(field, x, z, max_slope_deg);
    });
  }

private:
  using GroundSampler = std::function<GroundHit(float x, float z)>;
  Vector3Type slide_velocity{};
  bool sliding = false;

  static bool uphill_blocked(const GroundHit &here, const GroundHit &ahead,
                             float y, float step_height) {
    if (ahead.height > y + step_height) return true;
    return ahead.height > here.height && !ahead.walkable;
  }

  void update_ground(float dt, Vector3Type wish_dir, float speed,
                     const GroundSampler &ground) {
    if (dt <= 0.f || !ground) return;
    float wish_len =
        std::sqrt(wish_dir.x * wish_dir.x + wish_dir.z * wish_dir.z);
    Vector3Type dir = wish_len > 0.f
                          ? Vector3Type{wish_dir.x / wish_len, 0.f,
                                        wish_dir.z / wish_len}
                          : Vector3Type{};
    Vector3Type step{dir.x * (speed * dt), 0.f, dir.z * (speed * dt)};
    velocity.x = dir.x * speed;
    velocity.z = dir.z * speed;
    if (grounded) {
      GroundHit here = ground(position.x, position.z);
      if (position.y - here.height > snap_distance) {
        grounded = false;
      } else {
        position.y = here.height;
        ground_normal = here.normal;
        velocity.y = -ground_stick;
      }
    }
    if (grounded) {
      Vector3Type next{position.x + step.x, position.y, position.z + step.z};
      GroundHit cand = ground(next.x, next.z);
      float rise = cand.height - position.y;
      if (rise > 0.f) {
        if (rise <= step_height) {
          Vector3Type probe{next.x + dir.x * 0.15f, 0.f,
                            next.z + dir.z * 0.15f};
          GroundHit ahead = ground(probe.x, probe.z);
          if (ahead.walkable && ahead.height - cand.height <= step_height) {
            position = {next.x, cand.height, next.z};
            ground_normal = cand.normal;
          } else if (cand.walkable) {
            position = {next.x, cand.height, next.z};
            ground_normal = cand.normal;
          }
        }
      } else if (position.y - cand.height <= snap_distance) {
        if (cand.walkable) {
          position = {next.x, cand.height, next.z};
          ground_normal = cand.normal;
        } else {
          grounded = false;
        }
      } else {
        grounded = false;
      }
    }
    if (!grounded) {
      velocity.y += gravity * dt;
      GroundHit here = ground(position.x, position.z);
      GroundHit ahead = ground(position.x + step.x, position.z + step.z);
      if (!uphill_blocked(here, ahead, position.y, step_height)) {
        position.x += step.x;
        position.z += step.z;
      }
      Vector3Type slide_step{slide_velocity.x * dt, 0.f,
                             slide_velocity.z * dt};
      if (slide_step.x != 0.f || slide_step.z != 0.f) {
        GroundHit slide_here = ground(position.x, position.z);
        GroundHit slide_ahead =
            ground(position.x + slide_step.x, position.z + slide_step.z);
        if (!uphill_blocked(slide_here, slide_ahead, position.y,
                            step_height)) {
          position.x += slide_step.x;
          position.z += slide_step.z;
        } else {
          slide_velocity = {};
        }
      }
      position.y += velocity.y * dt;
      GroundHit below = ground(position.x, position.z);
      float horiz = std::sqrt(below.normal.x * below.normal.x +
                              below.normal.z * below.normal.z);
      float slide_travel = std::sqrt(slide_step.x * slide_step.x +
                                     slide_step.z * slide_step.z);
      float contact_gap = snap_distance;
      if (sliding && below.normal.y > 1e-6f)
        contact_gap += slide_travel * horiz / below.normal.y;
      bool contact = position.y <= below.height ||
                     (sliding && position.y - below.height <= contact_gap);
      if (contact) {
        position.y = below.height;
        ground_normal = below.normal;
        velocity.y = 0.f;
        if (below.walkable) {
          grounded = true;
          sliding = false;
          slide_velocity = {};
        } else {
          sliding = true;
          if (horiz > 1e-6f) {
            float accel = -gravity * horiz * dt;
            slide_velocity.x += below.normal.x / horiz * accel;
            slide_velocity.z += below.normal.z / horiz * accel;
            float slide_len = std::sqrt(slide_velocity.x * slide_velocity.x +
                                        slide_velocity.z * slide_velocity.z);
            if (slide_len > max_slide_speed && slide_len > 0.f) {
              float scale = max_slide_speed / slide_len;
              slide_velocity.x *= scale;
              slide_velocity.z *= scale;
            }
          }
        }
      } else {
        sliding = false;
        slide_velocity = {};
      }
    }
  }
};

} // namespace afterhours

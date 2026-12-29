#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

#include "../../developer.h"

#ifndef AFTERHOURS_SPRING_CRITICAL_ZETA
#define AFTERHOURS_SPRING_CRITICAL_ZETA 0.9999f
#endif
#ifndef AFTERHOURS_SPRING_REST_RATIO
#define AFTERHOURS_SPRING_REST_RATIO 1e-3f
#endif

namespace afterhours {
namespace motion {

inline constexpr float kCriticalZeta = AFTERHOURS_SPRING_CRITICAL_ZETA;
inline constexpr float kRestRatio = AFTERHOURS_SPRING_REST_RATIO;

struct Spring {
  float response = 0.3f;
  float bounce = 0.f;
  float rest_delta = 0.f;
  float rest_speed = 0.f;
  // Finish when the move looks finished (within 1% of its travel) instead
  // of waiting out the last invisible thousandth. A spring that settles
  // perceptually still lands exactly on target; it just stops sooner, so
  // on_complete and the next step are not held by motion nobody can see.
  bool perceptual = false;

  static Spring smooth() { return {.response = 0.3f, .bounce = 0.f}; }
  static Spring snappy() { return {.response = 0.22f, .bounce = 0.15f}; }
  static Spring bouncy() { return {.response = 0.35f, .bounce = 0.35f}; }
  static Spring gentle() { return {.response = 0.5f, .bounce = 0.f}; }
  // Named by the job, mapped onto the presets above so there is one set of
  // numbers to tune. No default changed: callers opt in by name.
  static Spring move() { return smooth(); }
  static Spring drawer() { return {.response = 0.35f, .bounce = 0.05f}; }
  static Spring rotate() { return {.response = 0.35f, .bounce = 0.1f}; }
  static Spring press() { return snappy(); }
  static Spring playful() { return bouncy(); }
  // Stiffness/damping/mass, for values copied from a physics tool or a
  // design spec in those units. Damping past critical gives bounce < 0,
  // which the solver now takes (overdamped: no overshoot, long tail).
  static Spring from_physics(float stiffness, float damping, float mass = 1.f) {
    mass = std::max(mass, 1e-6f);
    stiffness = std::max(stiffness, 1e-6f);
    const float w = std::sqrt(stiffness / mass);
    const float zeta = damping / (2.f * std::sqrt(stiffness * mass));
    return {.response = 2.f * std::numbers::pi_v<float> / w,
            .bounce = std::clamp(1.f - zeta, -4.f, 0.999f)};
  }
  static Spring from_freq_decay(float freq, float decay) {
    freq = std::max(freq, 1e-4f);
    return {.response = 2.f * std::numbers::pi_v<float> / freq,
            .bounce = std::clamp(1.f - decay / freq, 0.f, 0.999f)};
  }
};

struct SpringState {
  float x0 = 0.f;
  float v0 = 0.f;
  float target = 0.f;
};

struct SpringSample {
  float x = 0.f;
  float v = 0.f;
};

static float spring_omega(const Spring &s) {
  return 2.f * std::numbers::pi_v<float> / std::max(s.response, 1e-4f);
}
static float spring_zeta(const Spring &s) {
  // bounce < 0 is overdamped (zeta > 1), not an error to clamp away.
  return 1.f - std::clamp(s.bounce, -4.f, 0.999f);
}

static SpringSample spring_solve(const Spring &s, const SpringState &st,
                                 float t) {
  t = std::max(t, 0.f);
  const float w = spring_omega(s);
  const float z = spring_zeta(s);
  const float d0 = st.x0 - st.target;
  const float v0 = st.v0;
  if (z > 1.f + 1e-4f) {
    const float q = w * std::sqrt(z * z - 1.f);
    const float r1 = -z * w + q, r2 = -z * w - q; // both negative, r1 slower
    const float a = (v0 - r2 * d0) / (r1 - r2), b = d0 - a;
    const float e1 = std::exp(r1 * t), e2 = std::exp(r2 * t);
    return {st.target + a * e1 + b * e2, a * r1 * e1 + b * r2 * e2};
  }
  const float decay = std::exp(-z * w * t);
  if (z >= kCriticalZeta) {
    const float c = v0 + w * d0;
    const float d = decay * (d0 + c * t);
    const float v = decay * (v0 - w * c * t);
    return {st.target + d, v};
  }
  const float wd = w * std::sqrt(1.f - z * z);
  const float a = d0;
  const float b = (v0 + z * w * d0) / wd;
  const float cs = std::cos(wd * t), sn = std::sin(wd * t);
  const float d = decay * (a * cs + b * sn);
  const float v = decay * ((b * wd - z * w * a) * cs -
                           (a * wd + z * w * b) * sn);
  return {st.target + d, v};
}

static float spring_settle_time(const Spring &s, const SpringState &st) {
  const float w = spring_omega(s);
  const float z = spring_zeta(s);
  const float d0 = st.x0 - st.target;
  const float v0 = st.v0;
  float amp_d, amp_v, grow_d = 0.f, grow_v = 0.f;
  float rate = z * w; // envelope decay; overdamped tails decay slower
  if (z > 1.f + 1e-4f) {
    const float q = w * std::sqrt(z * z - 1.f);
    const float r1 = -z * w + q, r2 = -z * w - q;
    const float a = (v0 - r2 * d0) / (r1 - r2), b = d0 - a;
    amp_d = std::fabs(a) + std::fabs(b);
    amp_v = std::fabs(a * r1) + std::fabs(b * r2);
    rate = -r1;
  } else if (z >= kCriticalZeta) {
    const float c = v0 + w * d0;
    amp_d = std::fabs(d0);
    grow_d = std::fabs(c);
    amp_v = std::fabs(v0);
    grow_v = w * std::fabs(c);
  } else {
    const float wd = w * std::sqrt(1.f - z * z);
    const float b = (v0 + z * w * d0) / wd;
    amp_d = std::sqrt(d0 * d0 + b * b);
    const float vb = (w * w * d0 + z * w * v0) / wd;
    amp_v = std::sqrt(v0 * v0 + vb * vb);
  }
  const float scale = std::max(amp_d, amp_v / w);
  if (scale <= 0.f)
    return 0.f;
  const float ratio = s.perceptual ? 1e-2f : kRestRatio;
  const float eps_d = s.rest_delta > 0.f ? s.rest_delta : scale * ratio;
  const float eps_v = s.rest_speed > 0.f ? s.rest_speed : eps_d * w;
  auto under = [&](float t) {
    const float decay = std::exp(-rate * t);
    return decay * (amp_d + grow_d * t) <= eps_d &&
           decay * (amp_v + grow_v * t) <= eps_v;
  };
  float hi = s.response;
  for (int i = 0; i < 32 && !under(hi); ++i)
    hi *= 2.f;
  float lo = 0.f;
  for (int i = 0; i < 32; ++i) {
    const float mid = 0.5f * (lo + hi);
    (under(mid) ? hi : lo) = mid;
  }
  return hi;
}

// How long the move looks like it takes, whether or not the spring is set
// to finish there. For scheduling the thing after the spring (a readout, a
// second panel) without waiting out the invisible tail.
static float perceptual_duration(const Spring &s, const SpringState &st) {
  Spring p = s;
  p.perceptual = true;
  p.rest_delta = 0.f;
  p.rest_speed = 0.f;
  return spring_settle_time(p, st);
}

} // namespace motion
} // namespace afterhours

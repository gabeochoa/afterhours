#pragma once

// Circles and spheres beside boxes, with an impulse that doesn't know
// what a frame is.
//
// collision.h is the older system and it stays exactly as it was. It wants
// AABBs, it scales its impulse by dt, and it halves restitution above
// three quarters of maximum speed; games have tuned themselves around all
// three, so quietly changing them would move their gameplay. This header
// is the solver toss asked for instead: round shapes next to boxes in 2D
// and 3D, restitution as a plain number, and resolve() with no dt
// parameter at all, because an impulse is a change in momentum rather
// than a force applied for a while.
//
// It's deliberately not a physics engine. There's no rotation, no joints,
// no sleeping and no broadphase beyond the pair loop, and boxes stay
// axis-aligned. Open PRs cover the neighbouring ground: #304 has swept
// ellipses, #382 a spatial index for when the pair loop gets too big,
// #431 static 3D queries, and #538 picks one interaction candidate by
// priority. None of them resolves a ball hitting a crate, which is the
// sixty lines toss kept locally.
//
// Tunnelling gets an honest bound rather than a promise. step() divides
// itself so nothing travels more than half the smallest feature in the
// scene per substep, up to max_substeps; past that cap a fast enough body
// can still pass through a thin enough wall, and the test shows both sides
// of the line.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "../developer.h"
#include "../ecs.h"

namespace afterhours::collision_shapes {

struct Circle {
  Vector2Type center{0.f, 0.f};
  float radius = 0.5f;
};
struct Box2D {
  Vector2Type center{0.f, 0.f};
  Vector2Type half_extents{0.5f, 0.5f};
};
using Shape2D = std::variant<Circle, Box2D>;

struct Sphere {
  Vector3Type center{0.f, 0.f, 0.f};
  float radius = 0.5f;
};
struct Box3D {
  Vector3Type center{0.f, 0.f, 0.f};
  Vector3Type half_extents{0.5f, 0.5f, 0.5f};
};
using Shape3D = std::variant<Sphere, Box3D>;

struct SolveOptions {
  int iterations = 4;      // contact passes per substep
  int max_substeps = 64;   // the tunnelling bound above
  float resting_speed = 0.f;
  // Impacts slower than resting_speed don't bounce. Off by default,
  // because restitution that quietly depends on impact speed is one of
  // the things this solver exists to avoid; a game with jittering stacks
  // can ask for it out loud.
};

namespace detail {

template <std::size_t N> using V = std::array<float, N>;

template <std::size_t N> V<N> add(V<N> a, V<N> b) {
  for (std::size_t i = 0; i < N; i++)
    a[i] += b[i];
  return a;
}
template <std::size_t N> V<N> sub(V<N> a, V<N> b) {
  for (std::size_t i = 0; i < N; i++)
    a[i] -= b[i];
  return a;
}
template <std::size_t N> V<N> scale(V<N> a, float s) {
  for (float &v : a)
    v *= s;
  return a;
}
template <std::size_t N> float dot(V<N> a, V<N> b) {
  float out = 0;
  for (std::size_t i = 0; i < N; i++)
    out += a[i] * b[i];
  return out;
}
template <std::size_t N> float length(V<N> a) { return std::sqrt(dot(a, a)); }
template <std::size_t N> bool finite(V<N> a) {
  for (float v : a)
    if (!std::isfinite(v))
      return false;
  return true;
}

template <std::size_t N> struct CoreShape {
  bool round = true;
  V<N> center{};
  V<N> half{};
  float radius = 0.f;
  [[nodiscard]] bool usable() const {
    if (!finite(center))
      return false;
    if (round)
      return radius > 0.f && std::isfinite(radius);
    for (float h : half)
      if (!(h > 0.f) || !std::isfinite(h))
        return false;
    return true;
  }
  [[nodiscard]] float feature() const {
    if (round)
      return radius;
    return *std::min_element(half.begin(), half.end());
  }
};

template <std::size_t N> struct CoreContact {
  V<N> normal{}; // from the first shape toward the second
  V<N> point{};
  float penetration = 0.f;
};

template <std::size_t N>
std::optional<CoreContact<N>> round_round(const CoreShape<N> &a,
                                          const CoreShape<N> &b) {
  const V<N> delta = sub(b.center, a.center);
  const float dist = length(delta);
  const float reach = a.radius + b.radius;
  if (dist >= reach)
    return std::nullopt;
  CoreContact<N> out;
  // Coincident centres have no direction between them. Any stable one
  // beats a NaN, and the pair separates along it.
  out.normal = dist > 1e-8f ? scale(delta, 1.f / dist) : V<N>{1.f};
  out.penetration = reach - dist;
  out.point = add(a.center, scale(out.normal, a.radius - out.penetration / 2));
  return out;
}

// Normal points from the round shape toward the box.
template <std::size_t N>
std::optional<CoreContact<N>> round_box(const CoreShape<N> &round,
                                        const CoreShape<N> &box) {
  V<N> closest{};
  bool inside = true;
  for (std::size_t i = 0; i < N; i++) {
    closest[i] = std::clamp(round.center[i], box.center[i] - box.half[i],
                            box.center[i] + box.half[i]);
    inside = inside && closest[i] == round.center[i];
  }
  CoreContact<N> out;
  if (!inside) {
    const V<N> delta = sub(closest, round.center);
    const float dist = length(delta);
    if (dist >= round.radius)
      return std::nullopt;
    out.normal = scale(delta, 1.f / dist);
    out.penetration = round.radius - dist;
    out.point = closest;
    return out;
  }
  // The centre is in the box, so the shortest way out decides the face.
  int axis = 0;
  float exit = 1e30f;
  for (std::size_t i = 0; i < N; i++) {
    const float d = box.half[i] - std::abs(round.center[i] - box.center[i]);
    if (d < exit) {
      exit = d;
      axis = i;
    }
  }
  const float side = round.center[axis] >= box.center[axis] ? 1.f : -1.f;
  out.normal = {};
  out.normal[axis] = -side; // round toward box is back into the box
  out.penetration = round.radius + exit;
  out.point = round.center;
  out.point[axis] = box.center[axis] + side * box.half[axis];
  return out;
}

template <std::size_t N>
std::optional<CoreContact<N>> box_box(const CoreShape<N> &a,
                                      const CoreShape<N> &b) {
  int axis = 0;
  float least = 1e30f;
  for (std::size_t i = 0; i < N; i++) {
    const float overlap =
        a.half[i] + b.half[i] - std::abs(b.center[i] - a.center[i]);
    if (overlap <= 0.f)
      return std::nullopt;
    if (overlap < least) {
      least = overlap;
      axis = i;
    }
  }
  CoreContact<N> out;
  out.normal = {};
  out.normal[axis] = b.center[axis] >= a.center[axis] ? 1.f : -1.f;
  out.penetration = least;
  for (std::size_t i = 0; i < N; i++)
    out.point[i] = std::clamp((a.center[i] + b.center[i]) / 2,
                              std::max(a.center[i] - a.half[i],
                                       b.center[i] - b.half[i]),
                              std::min(a.center[i] + a.half[i],
                                       b.center[i] + b.half[i]));
  return out;
}

template <std::size_t N>
std::optional<CoreContact<N>> contact(const CoreShape<N> &a,
                                      const CoreShape<N> &b) {
  if (!a.usable() || !b.usable())
    return std::nullopt;
  if (a.round && b.round)
    return round_round(a, b);
  if (!a.round && !b.round)
    return box_box(a, b);
  if (a.round)
    return round_box(a, b);
  auto flipped = round_box(b, a);
  if (flipped)
    flipped->normal = scale(flipped->normal, -1.f);
  return flipped;
}

template <std::size_t N> struct State {
  CoreShape<N> shape;
  V<N> velocity{};
  float inverse_mass = 1.f;
  float restitution = 0.5f;
  float friction = 0.f;
};

template <std::size_t N>
bool resolve(State<N> &a, State<N> &b, const SolveOptions &options) {
  const float inv = a.inverse_mass + b.inverse_mass;
  if (!(inv > 0.f))
    return false;
  auto hit = contact(a.shape, b.shape);
  if (!hit)
    return false;
  const V<N> n = hit->normal;

  // Position first, split by inverse mass, so a ball resting on a floor
  // ends the step on the floor rather than a little inside it.
  const V<N> correction = scale(n, hit->penetration / inv);
  a.shape.center = sub(a.shape.center, scale(correction, a.inverse_mass));
  b.shape.center = add(b.shape.center, scale(correction, b.inverse_mass));

  const float vn = dot(sub(b.velocity, a.velocity), n);
  if (vn >= 0.f)
    return true; // already separating; an impulse would pull them back
  const float e =
      -vn <= options.resting_speed
          ? 0.f
          : std::clamp(std::min(a.restitution, b.restitution), 0.f, 1.f);
  const float impulse = -(1.f + e) * vn / inv;
  a.velocity = sub(a.velocity, scale(n, impulse * a.inverse_mass));
  b.velocity = add(b.velocity, scale(n, impulse * b.inverse_mass));

  const float mu = std::sqrt(std::max(0.f, a.friction) *
                             std::max(0.f, b.friction));
  if (mu > 0.f) {
    const V<N> rel = sub(b.velocity, a.velocity);
    const V<N> tangent_part = sub(rel, scale(n, dot(rel, n)));
    const float speed = length(tangent_part);
    if (speed > 1e-8f) {
      const V<N> tangent = scale(tangent_part, 1.f / speed);
      const float wanted = -dot(rel, tangent) / inv;
      const float friction_impulse =
          std::clamp(wanted, -mu * impulse, mu * impulse);
      a.velocity =
          sub(a.velocity, scale(tangent, friction_impulse * a.inverse_mass));
      b.velocity =
          add(b.velocity, scale(tangent, friction_impulse * b.inverse_mass));
    }
  }
  return true;
}

template <std::size_t N>
int substeps_for(const std::vector<State<N>> &bodies, float dt, V<N> gravity,
                 const SolveOptions &options) {
  float fastest = 0.f;
  float smallest = 1e30f;
  for (const auto &body : bodies) {
    if (!body.shape.usable())
      continue;
    smallest = std::min(smallest, body.shape.feature());
    if (body.inverse_mass > 0.f)
      fastest = std::max(fastest, length(body.velocity) + length(gravity) * dt);
  }
  if (fastest <= 0.f || smallest >= 1e29f)
    return 1;
  const float travel = fastest * dt;
  const int wanted =
      static_cast<int>(std::ceil(travel / (smallest * 0.5f)));
  return std::clamp(wanted, 1, std::max(1, options.max_substeps));
}

template <std::size_t N>
void step(std::vector<State<N>> &bodies, float dt, V<N> gravity,
          const SolveOptions &options) {
  if (!(dt > 0.f) || !std::isfinite(dt) || bodies.empty())
    return;
  const int substeps = substeps_for(bodies, dt, gravity, options);
  const float h = dt / substeps;
  for (int s = 0; s < substeps; s++) {
    for (auto &body : bodies) {
      if (!(body.inverse_mass > 0.f))
        continue;
      body.velocity = add(body.velocity, scale(gravity, h));
      body.shape.center = add(body.shape.center, scale(body.velocity, h));
    }
    for (int pass = 0; pass < std::max(1, options.iterations); pass++)
      for (size_t i = 0; i < bodies.size(); i++)
        for (size_t j = i + 1; j < bodies.size(); j++)
          resolve(bodies[i], bodies[j], options);
  }
}

template <std::size_t N>
std::vector<size_t> closest(std::span<const V<N>> points, V<N> centre,
                            float radius, size_t cap) {
  std::vector<std::pair<float, size_t>> found;
  if (!(radius >= 0.f) || cap == 0)
    return {};
  for (size_t i = 0; i < points.size(); i++) {
    if (!finite(points[i]))
      continue;
    const float d = length(sub(points[i], centre));
    if (d <= radius)
      found.emplace_back(d, i);
  }
  std::sort(found.begin(), found.end(), [](auto &a, auto &b) {
    return a.first != b.first ? a.first < b.first : a.second < b.second;
  });
  if (found.size() > cap)
    found.resize(cap);
  std::vector<size_t> out;
  out.reserve(found.size());
  for (auto &[d, i] : found)
    out.push_back(i);
  return out;
}

inline V<2> to_v(Vector2Type v) { return {v.x, v.y}; }
inline V<3> to_v(Vector3Type v) { return {v.x, v.y, v.z}; }
inline Vector2Type from_v(V<2> v) { return {v[0], v[1]}; }
inline Vector3Type from_v(V<3> v) { return {v[0], v[1], v[2]}; }

inline CoreShape<2> core(const Shape2D &shape) {
  if (auto *c = std::get_if<Circle>(&shape))
    return {true, to_v(c->center), {}, c->radius};
  const auto &b = std::get<Box2D>(shape);
  return {false, to_v(b.center), to_v(b.half_extents), 0.f};
}
inline CoreShape<3> core(const Shape3D &shape) {
  if (auto *s = std::get_if<Sphere>(&shape))
    return {true, to_v(s->center), {}, s->radius};
  const auto &b = std::get<Box3D>(shape);
  return {false, to_v(b.center), to_v(b.half_extents), 0.f};
}
inline void put_centre(Shape2D &shape, V<2> centre) {
  if (auto *c = std::get_if<Circle>(&shape))
    c->center = from_v(centre);
  else
    std::get<Box2D>(shape).center = from_v(centre);
}
inline void put_centre(Shape3D &shape, V<3> centre) {
  if (auto *s = std::get_if<Sphere>(&shape))
    s->center = from_v(centre);
  else
    std::get<Box3D>(shape).center = from_v(centre);
}

} // namespace detail

struct Contact2D {
  Vector2Type normal{0.f, 0.f}; // first shape toward second
  Vector2Type point{0.f, 0.f};
  float penetration = 0.f;
};
struct Contact3D {
  Vector3Type normal{0.f, 0.f, 0.f};
  Vector3Type point{0.f, 0.f, 0.f};
  float penetration = 0.f;
};

inline std::optional<Contact2D> contact(const Shape2D &a, const Shape2D &b) {
  auto hit = detail::contact(detail::core(a), detail::core(b));
  if (!hit)
    return std::nullopt;
  return Contact2D{detail::from_v(hit->normal), detail::from_v(hit->point),
                   hit->penetration};
}
inline std::optional<Contact3D> contact(const Shape3D &a, const Shape3D &b) {
  auto hit = detail::contact(detail::core(a), detail::core(b));
  if (!hit)
    return std::nullopt;
  return Contact3D{detail::from_v(hit->normal), detail::from_v(hit->point),
                   hit->penetration};
}

// inverse_mass of 0 is a static body: a floor, a wall, a crate nobody can
// move. restitution is the number it says it is, at every impact speed,
// and a pair uses the smaller of the two.
struct Body2D {
  Shape2D shape = Circle{};
  Vector2Type velocity{0.f, 0.f};
  float inverse_mass = 1.f;
  float restitution = 0.5f;
  float friction = 0.f;
  [[nodiscard]] Vector2Type center() const {
    return detail::from_v(detail::core(shape).center);
  }
  [[nodiscard]] bool is_static() const { return !(inverse_mass > 0.f); }
};
struct Body3D {
  Shape3D shape = Sphere{};
  Vector3Type velocity{0.f, 0.f, 0.f};
  float inverse_mass = 1.f;
  float restitution = 0.5f;
  float friction = 0.f;
  [[nodiscard]] Vector3Type center() const {
    return detail::from_v(detail::core(shape).center);
  }
  [[nodiscard]] bool is_static() const { return !(inverse_mass > 0.f); }
};

inline Body2D static_body(Shape2D shape, float restitution = 0.5f,
                          float friction = 0.f) {
  return {shape, {0.f, 0.f}, 0.f, restitution, friction};
}
inline Body3D static_body(Shape3D shape, float restitution = 0.5f,
                          float friction = 0.f) {
  return {shape, {0.f, 0.f, 0.f}, 0.f, restitution, friction};
}

namespace detail {
inline State<2> state(const Body2D &b) {
  return {core(b.shape), to_v(b.velocity), b.inverse_mass, b.restitution,
          b.friction};
}
inline State<3> state(const Body3D &b) {
  return {core(b.shape), to_v(b.velocity), b.inverse_mass, b.restitution,
          b.friction};
}
inline void write(Body2D &b, const State<2> &s) {
  put_centre(b.shape, s.shape.center);
  b.velocity = from_v(s.velocity);
}
inline void write(Body3D &b, const State<3> &s) {
  put_centre(b.shape, s.shape.center);
  b.velocity = from_v(s.velocity);
}
} // namespace detail

// One contact, corrected and impulsed. No dt, on purpose.
inline bool resolve(Body2D &a, Body2D &b, SolveOptions options = {}) {
  auto sa = detail::state(a), sb = detail::state(b);
  const bool hit = detail::resolve(sa, sb, options);
  detail::write(a, sa);
  detail::write(b, sb);
  return hit;
}
inline bool resolve(Body3D &a, Body3D &b, SolveOptions options = {}) {
  auto sa = detail::state(a), sb = detail::state(b);
  const bool hit = detail::resolve(sa, sb, options);
  detail::write(a, sa);
  detail::write(b, sb);
  return hit;
}

inline void step(std::span<Body2D> bodies, float dt,
                 Vector2Type gravity = {0.f, 0.f},
                 SolveOptions options = {}) {
  std::vector<detail::State<2>> states;
  states.reserve(bodies.size());
  for (const auto &b : bodies)
    states.push_back(detail::state(b));
  detail::step(states, dt, detail::to_v(gravity), options);
  for (size_t i = 0; i < bodies.size(); i++)
    detail::write(bodies[i], states[i]);
}
inline void step(std::span<Body3D> bodies, float dt,
                 Vector3Type gravity = {0.f, 0.f, 0.f},
                 SolveOptions options = {}) {
  std::vector<detail::State<3>> states;
  states.reserve(bodies.size());
  for (const auto &b : bodies)
    states.push_back(detail::state(b));
  detail::step(states, dt, detail::to_v(gravity), options);
  for (size_t i = 0; i < bodies.size(); i++)
    detail::write(bodies[i], states[i]);
}

// The closest few inside a radius, nearest first, at most cap of them.
// Catching, magnets and pickups all want this and none of them wants every
// entrant a trigger volume would report. Indices come back rather than
// copies so the caller keeps its own entities, and ties go to the earlier
// index so a shuffled scan still answers the same way. #538 is the other
// half of the question: it picks one by priority once distances are known.
inline std::vector<size_t>
closest_within_radius(std::span<const Vector2Type> points,
                      Vector2Type centre, float radius, size_t cap) {
  std::vector<detail::V<2>> converted;
  converted.reserve(points.size());
  for (auto p : points)
    converted.push_back(detail::to_v(p));
  return detail::closest<2>(converted, detail::to_v(centre), radius, cap);
}
inline std::vector<size_t>
closest_within_radius(std::span<const Vector3Type> points,
                      Vector3Type centre, float radius, size_t cap) {
  std::vector<detail::V<3>> converted;
  converted.reserve(points.size());
  for (auto p : points)
    converted.push_back(detail::to_v(p));
  return detail::closest<3>(converted, detail::to_v(centre), radius, cap);
}
inline std::vector<size_t>
closest_within_radius(std::span<const Body2D> bodies, Vector2Type centre,
                      float radius, size_t cap) {
  std::vector<Vector2Type> points;
  for (const auto &b : bodies)
    points.push_back(b.center());
  return closest_within_radius(std::span<const Vector2Type>(points), centre,
                               radius, cap);
}
inline std::vector<size_t>
closest_within_radius(std::span<const Body3D> bodies, Vector3Type centre,
                      float radius, size_t cap) {
  std::vector<Vector3Type> points;
  for (const auto &b : bodies)
    points.push_back(b.center());
  return closest_within_radius(std::span<const Vector3Type>(points), centre,
                               radius, cap);
}

// --- ECS -------------------------------------------------------------------
// The body is the position, so a game reads body.center() where it used to
// read a transform. Games with a transform they're not giving up can skip
// these and call step() on their own span.

struct HasBody2D : BaseComponent {
  Body2D body;
  HasBody2D() = default;
  explicit HasBody2D(Body2D b) : body(b) {}
};
struct HasBody3D : BaseComponent {
  Body3D body;
  HasBody3D() = default;
  explicit HasBody3D(Body3D b) : body(b) {}
};

struct StepBodies2D : System<HasBody2D> {
  Vector2Type gravity{0.f, -9.8f};
  SolveOptions options{};
  void once(float dt) override {
    std::vector<Body2D *> bodies;
    EntityQuery().whereHasComponent<HasBody2D>().for_each_stream(
        [&](Entity &e) { bodies.push_back(&e.get<HasBody2D>().body); });
    std::vector<detail::State<2>> states;
    for (auto *b : bodies)
      states.push_back(detail::state(*b));
    detail::step(states, dt, detail::to_v(gravity), options);
    for (size_t i = 0; i < bodies.size(); i++)
      detail::write(*bodies[i], states[i]);
  }
};
struct StepBodies3D : System<HasBody3D> {
  Vector3Type gravity{0.f, -9.8f, 0.f};
  SolveOptions options{};
  void once(float dt) override {
    std::vector<Body3D *> bodies;
    EntityQuery().whereHasComponent<HasBody3D>().for_each_stream(
        [&](Entity &e) { bodies.push_back(&e.get<HasBody3D>().body); });
    std::vector<detail::State<3>> states;
    for (auto *b : bodies)
      states.push_back(detail::state(*b));
    detail::step(states, dt, detail::to_v(gravity), options);
    for (size_t i = 0; i < bodies.size(); i++)
      detail::write(*bodies[i], states[i]);
  }
};

} // namespace afterhours::collision_shapes

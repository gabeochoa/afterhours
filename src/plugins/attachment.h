#pragma once


#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "../core/base_component.h"
#include "../developer.h"
#include "../ecs.h"
#include "math3d.h"

namespace afterhours {

struct Pose2D {
  float x = 0.f, y = 0.f, angle_deg = 0.f;
};

struct HasPose2D : BaseComponent {
  Pose2D pose;
  HasPose2D() = default;
  explicit HasPose2D(Pose2D p) : pose(p) {}
  HasPose2D(float x, float y, float a = 0.f) : pose{x, y, a} {}
};

struct Pose3D {
  Vec3 position{0.f, 0.f, 0.f};
  Quat rotation{0.f, 0.f, 0.f, 1.f};
  Vec3 scale{1.f, 1.f, 1.f};
};

struct HasPose3D : BaseComponent {
  Pose3D pose;
  HasPose3D() = default;
  explicit HasPose3D(Pose3D p) : pose(p) {}
};

// World-space when free; while attached the parent's motion is the motion,
// and detach_inheriting writes back what that was.
struct HasVelocity3D : BaseComponent {
  Vec3 linear{0.f, 0.f, 0.f};
  Vec3 angular{0.f, 0.f, 0.f}; // radians a second, world axes
};

// Named places on an entity: a hand, a tray slot, a tow hitch. The socket
// pose is local, so held copies need no per-type offset table at the call
// site, and one named socket holds one child.
struct HasSockets : BaseComponent {
  std::map<std::string, Pose3D> sockets;
  std::map<std::string, Pose2D> sockets_2d;
};

// One relation for items, furniture, hand-trucks and ropes: a child has one
// parent whichever dimension it lives in, cleanup detaches, and nesting is
// a chain. Reach, walkability and who may grab what stay the game's rules,
// passed in as a Filter.
struct AttachedTo : BaseComponent {
  EntityID parent = -1;
  std::string socket;
  Pose2D local;
  std::optional<Pose3D> local_3d;
  [[nodiscard]] bool attached() const { return parent >= 0; }
};

namespace attachment {

using Filter = std::function<bool(const Entity &child, const Entity &parent)>;

inline Pose2D compose(const Pose2D &parent, const Pose2D &local) {
  const float r = parent.angle_deg * DEG2RAD;
  const float c = std::cos(r), s = std::sin(r);
  return {parent.x + local.x * c - local.y * s,
          parent.y + local.x * s + local.y * c, parent.angle_deg + local.angle_deg};
}

inline OptEntity find(EntityCollection &ec, EntityID id) {
  for (auto &sp : ec.get_entities_for_mod())
    if (sp && sp->id == id) return *sp;
  return {};
}
inline OptEntity find(const EntityCollection &ec, EntityID id) {
  for (auto &sp : ec.get_entities())
    if (sp && sp->id == id) return *sp;
  return {};
}

inline bool attach(Entity &child, Entity &parent, Pose2D local = {},
                   std::string socket = "", const Filter &filter = nullptr) {
  if (child.id == parent.id) return false;
  if (filter && !filter(child, parent)) return false;
  if (parent.has<AttachedTo>() && parent.get<AttachedTo>().parent == child.id)
    return false;
  auto &rel = *child.toggleComponent<AttachedTo>(true);
  rel.parent = parent.id;
  rel.socket = std::move(socket);
  rel.local = local;
  rel.local_3d.reset();
  return true;
}

inline bool attach(EntityCollection &ec, Entity &child, Entity &parent,
                   Pose2D local = {}, std::string socket = "",
                   const Filter &filter = nullptr) {
  if (child.id == parent.id) return false;
  if (filter && !filter(child, parent)) return false;
  for (EntityID cur = parent.id; cur >= 0;) {
    if (cur == child.id) return false;
    const OptEntity e = find(ec, cur);
    if (!e || !e->has<AttachedTo>() || !e->get<AttachedTo>().attached()) break;
    cur = e->get<AttachedTo>().parent;
  }
  return attach(child, parent, local, std::move(socket));
}

inline void detach(Entity &child) { child.toggleComponent<AttachedTo>(false); }
inline bool is_attached(const Entity &e) {
  return e.has<AttachedTo>() && e.get<AttachedTo>().attached();
}
inline std::optional<EntityID> parent_of(const Entity &e) {
  if (!is_attached(e)) return std::nullopt;
  return e.get<AttachedTo>().parent;
}
inline std::vector<EntityID> children_of(const EntityCollection &ec, EntityID parent) {
  std::vector<EntityID> out;
  for (auto &sp : ec.get_entities())
    if (sp && is_attached(*sp) && sp->get<AttachedTo>().parent == parent)
      out.push_back(sp->id);
  return out;
}

inline std::optional<Pose2D> world_pose(const EntityCollection &ec,
                                        const Entity &e, int depth = 0) {
  if (depth > 64) return std::nullopt;
  if (is_attached(e)) {
    const OptEntity p = find(ec, e.get<AttachedTo>().parent);
    if (!p) return std::nullopt;
    auto pw = world_pose(ec, p.asE(), depth + 1);
    if (!pw) return std::nullopt;
    return compose(*pw, e.get<AttachedTo>().local);
  }
  if (e.has<HasPose2D>()) return e.get<HasPose2D>().pose;
  return std::nullopt;
}


inline Pose3D compose(const Pose3D &parent, const Pose3D &local) {
  const Vec3 scaled{local.position.x * parent.scale.x,
                    local.position.y * parent.scale.y,
                    local.position.z * parent.scale.z};
  const Vec3 moved = vector3_rotate_by_quaternion(scaled, parent.rotation);
  return {{parent.position.x + moved.x, parent.position.y + moved.y,
           parent.position.z + moved.z},
          quaternion_normalize(
              quaternion_multiply(parent.rotation, local.rotation)),
          {parent.scale.x * local.scale.x, parent.scale.y * local.scale.y,
           parent.scale.z * local.scale.z}};
}

inline bool attach_3d(EntityCollection &ec, Entity &child, Entity &parent,
                      Pose3D local = {}, std::string socket = "",
                      const Filter &filter = nullptr) {
  if (!attach(ec, child, parent, {}, std::move(socket), filter))
    return false;
  child.get<AttachedTo>().local_3d = local;
  return true;
}

inline std::optional<EntityID> held_in_socket(const EntityCollection &ec,
                                              EntityID parent,
                                              const std::string &socket) {
  for (auto &sp : ec.get_entities())
    if (sp && is_attached(*sp) && sp->get<AttachedTo>().parent == parent &&
        sp->get<AttachedTo>().socket == socket)
      return sp->id;
  return std::nullopt;
}

// "What drink is this player holding" without dual bookkeeping on both
// entities: the relation is stored once, on the child, and asked from
// either end.
template <typename T>
std::optional<EntityID> held_by(const EntityCollection &ec, EntityID parent) {
  for (EntityID child : children_of(ec, parent)) {
    const OptEntity e = find(ec, child);
    if (e && e->has<T>())
      return child;
  }
  return std::nullopt;
}

inline bool attach_to_socket(EntityCollection &ec, Entity &child,
                             Entity &parent, const std::string &socket,
                             const Filter &filter = nullptr) {
  if (!parent.has<HasSockets>())
    return false;
  const auto &sockets = parent.get<HasSockets>();
  if (const auto held = held_in_socket(ec, parent.id, socket);
      held && *held != child.id)
    return false; // one hand, one drink
  if (const auto it = sockets.sockets.find(socket);
      it != sockets.sockets.end())
    return attach_3d(ec, child, parent, it->second, socket, filter);
  if (const auto it = sockets.sockets_2d.find(socket);
      it != sockets.sockets_2d.end())
    return attach(ec, child, parent, it->second, socket, filter);
  return false;
}

inline std::optional<Pose3D> world_pose_3d(const EntityCollection &ec,
                                           const Entity &e, int depth = 0) {
  if (depth > 64) return std::nullopt;
  if (is_attached(e) && e.get<AttachedTo>().local_3d) {
    const OptEntity p = find(ec, e.get<AttachedTo>().parent);
    if (!p) return std::nullopt;
    auto pw = world_pose_3d(ec, p.asE(), depth + 1);
    if (!pw) return std::nullopt;
    return compose(*pw, *e.get<AttachedTo>().local_3d);
  }
  if (e.has<HasPose3D>()) return e.get<HasPose3D>().pose;
  return std::nullopt;
}

struct Velocity3D {
  Vec3 linear{0.f, 0.f, 0.f};
  Vec3 angular{0.f, 0.f, 0.f};
};

// Rigid motion: an attached child's velocity is its parent's, plus the
// swing of being off-centre (omega x r). That swing is why a dropped tray
// at arm's length does not fall straight down.
inline Velocity3D world_velocity(const EntityCollection &ec, const Entity &e,
                                 int depth = 0) {
  if (depth <= 64 && is_attached(e) && e.get<AttachedTo>().local_3d) {
    if (const OptEntity p = find(ec, e.get<AttachedTo>().parent)) {
      Velocity3D v = world_velocity(ec, p.asE(), depth + 1);
      const auto mine = world_pose_3d(ec, e);
      const auto theirs = world_pose_3d(ec, p.asE());
      if (mine && theirs) {
        const Vec3 r{mine->position.x - theirs->position.x,
                     mine->position.y - theirs->position.y,
                     mine->position.z - theirs->position.z};
        const Vec3 swing = vector3_cross_product(v.angular, r);
        v.linear = {v.linear.x + swing.x, v.linear.y + swing.y,
                    v.linear.z + swing.z};
      }
      return v;
    }
  }
  if (e.has<HasVelocity3D>())
    return {e.get<HasVelocity3D>().linear, e.get<HasVelocity3D>().angular};
  return {};
}

// Drop it where it is, moving how it was moving. Pose and velocity are
// written before the relation goes, so there is no frame at the origin.
inline bool detach_inheriting(EntityCollection &ec, Entity &child) {
  const auto pose = world_pose_3d(ec, child);
  if (!pose || !is_attached(child))
    return false;
  const Velocity3D velocity = world_velocity(ec, child);
  child.addComponentIfMissing<HasPose3D>().pose = *pose;
  auto &v = child.addComponentIfMissing<HasVelocity3D>();
  v.linear = velocity.linear;
  v.angular = velocity.angular;
  detach(child);
  return true;
}

inline int prune(EntityCollection &ec) {
  int n = 0;
  for (auto &sp : ec.get_entities_for_mod()) {
    if (!sp || !is_attached(*sp)) continue;
    const OptEntity p = find(ec, sp->get<AttachedTo>().parent);
    if (sp->cleanup || !p || p->cleanup) { detach(*sp); n++; }
  }
  return n;
}

}
}

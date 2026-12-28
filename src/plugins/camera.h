#pragma once

// The 2D camera, on every backend that can draw one.
//
// This was the last raylib-only dependency in tetr-afterhours: HasCamera
// held a raylib::Camera2D, and everywhere else the setters warned once and
// the begin/end systems didn't exist at all. That was strange even when it
// was written, because graphics::Camera2D and begin_mode_2d were already
// backend-agnostic -- sokol pushes the same transform raylib does, in the
// same order. So the component now holds a plain View2D and converts at the
// edge where it has to talk to a backend.
//
// plant-the-wasteland asked for the maths in the same breath (G3: "even just
// math: fit, zoom-to-cursor, clamp, follow-lerp"), having hand-rolled it
// over a warn-once stub. It lives on View2D rather than on the component, so
// a callback app with no entity gets it too:
//
//   camera::View2D view;
//   view.follow(player, dt, 4.f);
//   view.clamp_to(world, {w, h});
//   camera::begin(view); draw_world(); camera::end();
//
// NONE and PSX can't apply a transform, and they don't pretend to. The maths
// works there, because it's arithmetic, while begin() warns once and draws
// untransformed. That's a better lie than the old one, where setting a zoom
// was itself "not implemented".

#include <algorithm>
#include <cmath>

#include "../config.h"
#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../warn_once.h"

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../graphics.h"
#define AFTER_HOURS_CAMERA_HAS_GRAPHICS 1
#endif

namespace afterhours {

struct camera : developer::Plugin {
  // The 3D projection and update_camera constants live here too, not in a
  // namespace of the same name in drawing_helpers_3d.h: a TU that included
  // both headers didn't compile at all, so WM had to hide its camera
  // panels in their own TUs. camera::PERSPECTIVE still reads the same.
  static constexpr int PERSPECTIVE = 0;
  static constexpr int ORTHOGRAPHIC = 1;
  // update_camera modes (raylib CameraMode numbering).
  static constexpr int CUSTOM = 0;
  static constexpr int FREE = 1;
  static constexpr int ORBITAL = 2;
  static constexpr int FIRST_PERSON = 3;
  static constexpr int THIRD_PERSON = 4;

  // Screen is offset + R(rotation) * zoom * (world - target), which is what
  // both backends push. Field names and the 0.75 default zoom are the ones
  // HasCamera always had, so cam.camera.target still means what it meant.
  struct View2D {
    Vector2Type offset{0.f, 0.f};
    Vector2Type target{0.f, 0.f};
    float rotation = 0.f; // degrees, as both backends take it
    float zoom = 0.75f;

#ifdef AFTER_HOURS_CAMERA_HAS_GRAPHICS
    [[nodiscard]] graphics::Camera2D backend() const {
      return {{offset.x, offset.y}, {target.x, target.y}, rotation, zoom};
    }
    [[nodiscard]] graphics::Camera2D to_graphics() const { return backend(); }
#endif

    // Through the backend when there is one, so this can't drift away from
    // the transform that actually drew the frame. The fallback is sokol's
    // own formula, for a build with nothing to draw with.
    [[nodiscard]] Vector2Type screen_to_world(Vector2Type p) const {
#ifdef AFTER_HOURS_CAMERA_HAS_GRAPHICS
      const auto w = graphics::get_screen_to_world_2d({p.x, p.y}, backend());
      return {w.x, w.y};
#else
      const float z = zoom == 0.f ? 1.f : zoom;
      const float x = (p.x - offset.x) / z, y = (p.y - offset.y) / z;
      const float r = -rotation * 3.14159265358979323846f / 180.f;
      const float c = std::cos(r), s = std::sin(r);
      return {x * c - y * s + target.x, x * s + y * c + target.y};
#endif
    }
    [[nodiscard]] Vector2Type world_to_screen(Vector2Type p) const {
#ifdef AFTER_HOURS_CAMERA_HAS_GRAPHICS
      const auto w = graphics::get_world_to_screen_2d({p.x, p.y}, backend());
      return {w.x, w.y};
#else
      const float z = zoom == 0.f ? 1.f : zoom;
      const float x = p.x - target.x, y = p.y - target.y;
      const float r = rotation * 3.14159265358979323846f / 180.f;
      const float c = std::cos(r), s = std::sin(r);
      return {offset.x + (x * c - y * s) * z, offset.y + (x * s + y * c) * z};
#endif
    }

    // What's on screen, in world units. Rotated, this is the bounding box of
    // the four corners, which is what culling wants and not quite what a
    // minimap frame wants.
    [[nodiscard]] RectangleType visible_rect(Vector2Type screen) const {
      const Vector2Type corners[4] = {
          screen_to_world({0, 0}), screen_to_world({screen.x, 0}),
          screen_to_world({0, screen.y}), screen_to_world(screen)};
      float x0 = corners[0].x, y0 = corners[0].y, x1 = x0, y1 = y0;
      for (const auto c : corners) {
        x0 = std::min(x0, c.x); y0 = std::min(y0, c.y);
        x1 = std::max(x1, c.x); y1 = std::max(y1, c.y);
      }
      return {x0, y0, x1 - x0, y1 - y0};
    }

    void centre_on(Vector2Type world, Vector2Type screen) {
      target = world;
      offset = {screen.x * 0.5f, screen.y * 0.5f};
    }

    // Show all of `world`, centred, with `padding` screen pixels to spare.
    // Rotation goes back to zero, because "fit this rectangle" has no honest
    // answer at an angle the caller didn't mention.
    void fit(RectangleType world, Vector2Type screen, float padding = 0.f) {
      const float w = std::max(1.f, screen.x - 2.f * padding);
      const float h = std::max(1.f, screen.y - 2.f * padding);
      if (world.width <= 0.f || world.height <= 0.f) return;
      rotation = 0.f;
      zoom = std::min(w / world.width, h / world.height);
      centre_on({world.x + world.width * 0.5f,
                 world.y + world.height * 0.5f},
                screen);
    }

    // Zoom so the world under the cursor stays under the cursor. Clamping
    // happens before the correction, since correcting for a zoom you then
    // refuse is how a camera slides while pinned at its limit.
    void zoom_to_cursor(Vector2Type cursor, float factor, float min_zoom,
                        float max_zoom) {
      if (!(factor > 0.f)) return;
      set_zoom_to_cursor(cursor, zoom * factor, min_zoom, max_zoom);
    }
    void set_zoom_to_cursor(Vector2Type cursor, float wanted, float min_zoom,
                            float max_zoom) {
      const Vector2Type under = screen_to_world(cursor);
      zoom = std::clamp(wanted, std::max(0.0001f, min_zoom),
                        std::max(min_zoom, max_zoom));
      const Vector2Type now = world_to_screen(under);
      offset.x += cursor.x - now.x;
      offset.y += cursor.y - now.y;
    }

    // Keep the view inside `world` where it fits, and centre it on the axis
    // where it doesn't. A world smaller than the screen otherwise pins to a
    // corner and shows void on one side only, which looks like a bug even
    // when it's the arithmetic you asked for.
    void clamp_to(RectangleType world, Vector2Type screen) {
      const RectangleType v = visible_rect(screen);
      float dx = 0.f, dy = 0.f;
      if (v.width >= world.width)
        dx = (world.x + world.width * 0.5f) - (v.x + v.width * 0.5f);
      else if (v.x < world.x)
        dx = world.x - v.x;
      else if (v.x + v.width > world.x + world.width)
        dx = (world.x + world.width) - (v.x + v.width);
      if (v.height >= world.height)
        dy = (world.y + world.height * 0.5f) - (v.y + v.height * 0.5f);
      else if (v.y < world.y)
        dy = world.y - v.y;
      else if (v.y + v.height > world.y + world.height)
        dy = (world.y + world.height) - (v.y + v.height);
      // Moving the target by a world delta moves the visible rect by the
      // same delta, rotated or not, because target is applied first.
      target.x += dx;
      target.y += dy;
    }

    // Exponential follow, so the feel doesn't change with the frame rate the
    // way a fixed lerp factor does. `rate` is roughly "how many times a
    // second it closes most of the gap": 4 is a lazy game camera, 12 is
    // nearly locked on. Only the target moves; set offset once with
    // centre_on, or the player won't be where you think.
    void follow(Vector2Type world, float dt, float rate) {
      if (dt <= 0.f || rate <= 0.f) return;
      const float t = 1.f - std::exp(-rate * dt);
      target.x += (world.x - target.x) * t;
      target.y += (world.y - target.y) * t;
    }

    // Drag the world by a screen delta, the way a middle-mouse pan reads.
    void pan_screen(Vector2Type delta) {
      offset.x += delta.x;
      offset.y += delta.y;
    }
  };

  static void begin(const View2D &view) {
#ifdef AFTER_HOURS_CAMERA_HAS_GRAPHICS
    graphics::begin_mode_2d(view.backend());
#else
    (void)view;
    warn_once(0, "@notimplemented camera::begin on this backend (no 2D "
                 "transform to push; the View2D maths still works)");
#endif
  }
  static void end() {
#ifdef AFTER_HOURS_CAMERA_HAS_GRAPHICS
    graphics::end_mode_2d();
#endif
  }

  struct HasCamera : public BaseComponent {
    View2D camera;

    void set_position(Vector2Type position) { camera.target = position; }
    void set_position(float x, float y) { camera.target = {x, y}; }
    void set_offset(Vector2Type offset) { camera.offset = offset; }
    void set_offset(float x, float y) { camera.offset = {x, y}; }
    void set_zoom(float zoom) { camera.zoom = zoom; }
    void set_rotation(float rotation) { camera.rotation = rotation; }
  };

  struct BeginCameraMode : System<HasCamera> {
    virtual void once(float) const override {
#ifdef AFTER_HOURS_CAMERA_HAS_GRAPHICS
      if (auto *cam = EntityHelper::get_singleton_cmp<HasCamera>())
        begin(cam->camera);
#else
      warn_once(0, "@notimplemented camera::BeginCameraMode on this backend "
                   "(it has no graphics API to transform)");
#endif
    }
  };

  struct EndCameraMode : System<HasCamera> {
    virtual void once(float) const override {
      if (EntityHelper::get_singleton_cmp<HasCamera>()) end();
    }
  };

  static void add_singleton_components(Entity &entity) {
    entity.addComponent<HasCamera>();
    EntityHelper::registerSingleton<HasCamera>(entity);
  }

  static void enforce_singletons(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<developer::EnforceSingleton<HasCamera>>());
  }

  static void register_update_systems(SystemManager &) {}

  static void register_begin_camera(SystemManager &sm) {
    sm.register_render_system(std::make_unique<BeginCameraMode>());
  }

  static void register_end_camera(SystemManager &sm) {
    sm.register_render_system(std::make_unique<EndCameraMode>());
  }
};

// The name the backend-agnostic slice gave this state before View2D
// brought the maths. One type, both spellings.
using Camera2DState = camera::View2D;

// Compile-time verification that camera satisfies the PluginCore concept
static_assert(developer::PluginCore<camera>,
              "camera must implement the core plugin interface");

struct CameraPlugin {
  Vector2Type target{0.f, 0.f};
  Vector2Type offset{0.f, 0.f};
  float rotation = 0.f;
  float zoom = 0.75f;
  bool with_begin_end = false;

  void install(PluginContext &ctx) const {
    const bool existed = ctx.collection.has_singleton<camera::HasCamera>();
    auto &cam = ctx.ensure_singleton<camera::HasCamera>();
    if (!existed) {
      cam.camera.target = target;
      cam.camera.offset = offset;
      cam.camera.rotation = rotation;
      cam.camera.zoom = zoom;
    }
    if (with_begin_end) {
      ctx.add_system(Stage::PreRender,
                     std::make_unique<camera::BeginCameraMode>());
      ctx.add_system(Stage::OverlayRender,
                     std::make_unique<camera::EndCameraMode>());
    }
  }
};
static_assert(InstallablePlugin<CameraPlugin>);

} // namespace afterhours

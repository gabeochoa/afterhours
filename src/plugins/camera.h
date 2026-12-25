#pragma once

#include <algorithm>
#include <cmath>

#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../warn_once.h"
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../graphics.h"
#endif

namespace afterhours {

struct camera : developer::Plugin {
  // screen = offset + R(rotation) * zoom * (world - target)
  struct View2D {
    Vector2Type offset{0.f, 0.f};
    Vector2Type target{0.f, 0.f};
    float rotation = 0.f; // degrees, as both backends take it
    float zoom = 0.75f;

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
    [[nodiscard]] graphics::Camera2D backend() const {
      return {{offset.x, offset.y}, {target.x, target.y}, rotation, zoom};
    }
#endif

    [[nodiscard]] Vector2Type screen_to_world(Vector2Type p) const {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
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
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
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

    void clamp_to(RectangleType world, Vector2Type screen) {
      const RectangleType v = visible_rect(screen);
      const auto axis = [](float at, float size, float want, float extent) {
        if (size >= extent) return want + extent * 0.5f - (at + size * 0.5f);
        if (at < want) return want - at;
        return at + size > want + extent ? want + extent - (at + size) : 0.f;
      };
      target.x += axis(v.x, v.width, world.x, world.width);
      target.y += axis(v.y, v.height, world.y, world.height);
    }

    void follow(Vector2Type world, float dt, float rate) {
      if (dt <= 0.f || rate <= 0.f) return;
      const float t = 1.f - std::exp(-rate * dt);
      target.x += (world.x - target.x) * t;
      target.y += (world.y - target.y) * t;
    }

    void pan_screen(Vector2Type delta) {
      offset.x += delta.x;
      offset.y += delta.y;
    }
  };

  // NONE/PSX: maths works, begin warns once and draws untransformed.
  static void begin(const View2D &view) {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
    graphics::begin_mode_2d(view.backend());
#else
    (void)view;
    warn_once(0, "@notimplemented camera::begin on this backend (no 2D "
                 "transform to push; the View2D maths still works)");
#endif
  }
  static void end() {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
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
      if (auto *cam = EntityHelper::get_singleton_cmp<HasCamera>())
        begin(cam->camera);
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

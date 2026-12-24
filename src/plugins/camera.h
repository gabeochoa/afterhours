#pragma once

// 2D camera singleton; state is backend-neutral, only the bracket differs.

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

// Same fields and order as graphics::Camera2D.
struct Camera2DState {
  Vector2Type offset{0.f, 0.f};
  Vector2Type target{0.f, 0.f};
  float rotation = 0.f;
  float zoom = 0.75f;

#ifdef AFTER_HOURS_CAMERA_HAS_GRAPHICS
  graphics::Camera2D to_graphics() const {
    return graphics::Camera2D{{offset.x, offset.y},
                               {target.x, target.y},
                               rotation,
                               zoom};
  }
#endif
};

struct camera : developer::Plugin {
  struct HasCamera : public BaseComponent {
    Camera2DState camera;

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
      if (auto *camera_entity = EntityHelper::get_singleton_cmp<HasCamera>())
        graphics::begin_mode_2d(camera_entity->camera.to_graphics());
#else
      warn_once(0, "@notimplemented camera::BeginCameraMode on this backend "
                   "(it has no graphics API to transform)");
#endif
    }
  };

  struct EndCameraMode : System<HasCamera> {
    virtual void once(float) const override {
#ifdef AFTER_HOURS_CAMERA_HAS_GRAPHICS
      if (EntityHelper::get_singleton_cmp<HasCamera>())
        graphics::end_mode_2d();
#endif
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
    if (!existed)
      cam.camera = {offset, target, rotation, zoom};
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

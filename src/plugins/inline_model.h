#pragma once

// A 3D model as inline text: "[model:watermelon]" in a sentence.
//
// One render target per registered model, not per mention, so a paragraph
// with ten watermelons costs one small 3D pass when the angle changes and
// ten quads after that. The angle comes from graphics::get_time(), which is
// simulated headless, so screenshots don't depend on how fast the machine
// was that day. Angles quantize to whole degrees for the same reason a
// cache exists at all.
//
// raylib only, like models themselves. Elsewhere registration still works
// and layout still reserves the box, but nothing paints in it -- which is
// honest, and the alt text is there for anyone who needs it.

#include <cmath>
#include <memory>
#include <string>

#include "models.h"
#include "ui/inline_objects.h"

namespace afterhours {

struct InlineModelOptions {
  float width_em = 0.f; // 0 derives it from the model, so nothing stretches
  float spin_deg_per_second = 40.f; // 0 holds the pose
  float yaw_deg = 25.f;
  float pitch_deg = 18.f; // camera above the model
  int tile = 192;         // texture size, whatever the font size is
  std::string alt;
};

#ifdef AFTER_HOURS_USE_RAYLIB
namespace inline_model_detail {

struct Target {
  raylib::RenderTexture2D rt{};
  int angle = -100000;
  ~Target() {
    if (rt.id != 0)
      gpu_ledger::unload_render_texture(rt);
  }
};

inline void render(Target &target, const ModelType &model,
                   const InlineModelOptions &opts, int angle) {
  if (target.rt.id == 0) {
    // The texture carries the box's aspect exactly. A square target drawn
    // into a wider box is where the stretch came from.
    target.rt = gpu_ledger::load_render_texture(
        static_cast<int>(std::lround(opts.tile * opts.width_em)), opts.tile);
    raylib::SetTextureFilter(target.rt.texture,
                             raylib::TEXTURE_FILTER_BILINEAR);
  }
  target.angle = angle;
  const Bounds b = model_bounds(model);
  const Vector3Type center = b.center();
  const float radius = b.radius() > 0.f ? b.radius() : 1.f;
  const float yaw = static_cast<float>(angle) * 3.14159265f / 180.f;
  const float pitch = opts.pitch_deg * 3.14159265f / 180.f;
  raylib::Camera3D cam{};
  cam.position = {center.x + radius * 3.f * std::sin(yaw) * std::cos(pitch),
                  center.y + radius * 3.f * std::sin(pitch),
                  center.z + radius * 3.f * std::cos(yaw) * std::cos(pitch)};
  cam.target = center;
  cam.up = {0.f, 1.f, 0.f};
  // Orthographic, framed on the height it'll actually project to. The
  // bounding sphere is the obvious choice and it's wrong: a watermelon
  // fills barely a third of its own sphere, so it came out tiny.
  const Vector3Type size = b.size();
  cam.fovy = (size.y * std::cos(pitch) +
              std::max(size.x, size.z) * std::sin(pitch)) *
             1.04f;
  cam.projection = raylib::CAMERA_ORTHOGRAPHIC;
  raylib::BeginTextureMode(target.rt);
  raylib::ClearBackground({0, 0, 0, 0});
  raylib::BeginMode3D(cam);
  raylib::DrawModel(model, {0, 0, 0}, 1.f, raylib::WHITE);
  raylib::EndMode3D();
  raylib::EndTextureMode();
}

} // namespace inline_model_detail
#endif

// Register a loaded model under "[model:<name>]". The model has to outlive
// the registration, which ModelLibrary entries do.
inline void register_inline_model(const std::string &name,
                                  const ModelType &model,
                                  InlineModelOptions opts = {}) {
#ifdef AFTER_HOURS_USE_RAYLIB
  if (opts.width_em <= 0.f) {
    // Widest the model ever projects while spinning, over the height it
    // projects to. A stable box has to hold the widest angle, the way an
    // emoji box doesn't resize as it animates.
    const Vector3Type size = model_bounds(model).size();
    const float pitch = opts.pitch_deg * 3.14159265f / 180.f;
    const float projected_h = size.y * std::cos(pitch) +
                              std::max(size.x, size.z) * std::sin(pitch);
    opts.width_em = projected_h > 0.f
                        ? std::hypot(size.x, size.z) / projected_h
                        : 1.f;
  }
#else
  if (opts.width_em <= 0.f) opts.width_em = 1.f;
#endif
  ui::InlineObjectEntry entry;
  entry.width_em = opts.width_em;
  entry.alt = opts.alt.empty() ? name : opts.alt;
#ifdef AFTER_HOURS_USE_RAYLIB
  auto target = std::make_shared<inline_model_detail::Target>();
  entry.update = [target, &model, opts] {
    const int angle = static_cast<int>(std::lround(
        opts.yaw_deg +
        graphics::get_time() * opts.spin_deg_per_second));
    if (angle != target->angle)
      inline_model_detail::render(*target, model, opts, angle);
  };
  entry.texture = [target, opts] -> std::optional<ui::InlineTexture> {
    if (target->rt.id == 0)
      return std::nullopt;
    // Render targets come out upside down, and a negative source height is
    // how raylib wants to hear about it.
    return ui::InlineTexture{
        target->rt.texture,
        {0.f, 0.f, static_cast<float>(target->rt.texture.width),
         -static_cast<float>(opts.tile)}};
  };
#else
  (void)model;
#endif
  ui::register_inline_object("model:" + name, std::move(entry));
}

inline bool register_inline_model(const std::string &name,
                                  InlineModelOptions opts = {}) {
  if (!ModelLibrary::get().contains(name)) {
    log_error("inline model '{}' isn't in ModelLibrary", name);
    return false;
  }
  register_inline_model(name, ModelLibrary::get().get(name), std::move(opts));
  return true;
}

} // namespace afterhours

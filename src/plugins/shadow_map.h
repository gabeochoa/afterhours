#pragma once

// The shadow map lives in models.h, because cards and lit models both
// need it and house_of_cards.h already sits on top of that header. This
// file is the name a game goes looking for.
//
//   ShadowMap shadows;
//   shadows.render(light_direction, scene_bounds, [&] {
//     shadows.draw_caster(house, model_transform(pos, yaw, scale));
//   });
//   shadows.draw_receiver(ground, material, shader, identity);
//
// Raylib only. Other backends don't declare any of this; there's no stub.

#include "../drawing_helpers_3d.h"
#include "models.h"

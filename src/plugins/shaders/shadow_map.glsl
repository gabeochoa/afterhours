// One directional shadow map, for whatever lighting function follows.
// afterhours_shadow_factor() is how much of the direct light reaches a
// point: 1 in the open, and 1 - strength in shadow. DEFAULT_LIGHTING calls
// it when AH_SHADOW_MAP is defined; a game's own function can call it too
// (ah_shadow_factor is the same function), since this is spliced in above
// it. The depth texture rides the material's occlusion slot.
uniform sampler2D ahShadowTex;
uniform mat4 ahLightVP;
uniform vec4 ahShadowParams; // texel, normal offset, bias, enabled
uniform vec2 ahShadowStyle;  // strength, PCF radius in texels
uniform float ahShadowSlope; // extra bias multiple at a grazing angle

float afterhours_shadow_factor(vec3 world_pos, vec3 world_normal) {
  if (ahShadowParams.w < 0.5) return 1.0;
  vec4 clip = ahLightVP * vec4(world_pos + world_normal * ahShadowParams.y, 1.0);
  vec3 p = clip.xyz / clip.w * 0.5 + 0.5;
  // Outside the light's box there is no information, so no shadow.
  if (p.z > 1.0 || p.z < 0.0) return 1.0;
  if (any(lessThan(p.xy, vec2(0.0))) || any(greaterThan(p.xy, vec2(1.0))))
    return 1.0;
  // Slopes facing away from the light sample their own texel at a grazing
  // angle, so the bias grows as the surface turns. The direction is the
  // map's, not a uniform the caller could disagree with.
  vec3 light_axis = normalize(vec3(ahLightVP[0][2], ahLightVP[1][2],
                                 ahLightVP[2][2]));
  float slope = 1.0 - abs(dot(normalize(world_normal), light_axis));
  float bias = ahShadowParams.z * (1.0 + ahShadowSlope * slope);
  float lit = 0.0;
  for (int y = -1; y <= 1; y++)
    for (int x = -1; x <= 1; x++) {
      float stored = texture(ahShadowTex,
          p.xy + vec2(float(x), float(y)) * ahShadowParams.x * ahShadowStyle.y).r;
      lit += p.z - bias <= stored ? 1.0 : 0.0;
    }
  return 1.0 - (1.0 - lit / 9.0) * ahShadowStyle.x;
}
float ah_shadow_factor(vec3 world_pos, vec3 world_normal) {
  return afterhours_shadow_factor(world_pos, world_normal);
}

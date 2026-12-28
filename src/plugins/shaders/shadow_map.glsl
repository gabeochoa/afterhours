// One directional shadow map, for whatever lighting function follows.
// afterhours_shadow_factor() is how much of the direct light reaches a
// point: 1 in the open, 0 in shadow, between the two along an edge.
// DEFAULT_LIGHTING calls it when AH_SHADOW_MAP is defined; a game's own
// lighting function can call it too, since this is spliced in above it.
uniform sampler2D ahShadowTex;
uniform mat4 ahLightVP;
uniform float ahShadowBias;
uniform float ahShadowTexel; // 1 / shadow map size

float afterhours_shadow_factor(vec3 world_pos, vec3 world_normal) {
  vec4 clip = ahLightVP * vec4(world_pos, 1.0);
  vec3 p = clip.xyz / clip.w * 0.5 + 0.5;
  // Outside the light's box there is no information, so no shadow. The
  // far plane is the one edge that gets the opposite answer: behind it
  // everything the map saw is in front of you.
  if (p.z > 1.0) return 1.0;
  if (any(lessThan(p.xy, vec2(0.0))) || any(greaterThan(p.xy, vec2(1.0))))
    return 1.0;
  // Slopes facing away from the light sample their own texel at a grazing
  // angle, so the bias grows as the surface turns. world_normal is only
  // here for that; the direction itself is the map's, not a uniform the
  // caller could disagree with.
  vec3 light_axis = normalize(vec3(ahLightVP[0][2], ahLightVP[1][2],
                                 ahLightVP[2][2]));
  float slope = 1.0 - abs(dot(normalize(world_normal), light_axis));
  float bias = ahShadowBias * (1.0 + 3.0 * slope);
  float lit = 0.0;
  for (int y = -1; y <= 1; y++)
    for (int x = -1; x <= 1; x++) {
      float stored =
          texture(ahShadowTex, p.xy + vec2(x, y) * ahShadowTexel).r;
      lit += p.z - bias <= stored ? 1.0 : 0.0;
    }
  return lit / 9.0;
}

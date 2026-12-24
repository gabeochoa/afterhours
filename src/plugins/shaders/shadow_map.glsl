// Spliced above the lighting fn; factor is 1 open, 0 shadow, between at edges.
uniform sampler2D ahShadowTex;
uniform mat4 ahLightVP;
uniform float ahShadowBias;
uniform float ahShadowTexel; // 1 / shadow map size

float afterhours_shadow_factor(vec3 world_pos, vec3 world_normal) {
  vec4 clip = ahLightVP * vec4(world_pos, 1.0);
  vec3 p = clip.xyz / clip.w * 0.5 + 0.5;
  // Outside the light box: no information, no shadow.
  if (p.z > 1.0) return 1.0;
  if (any(lessThan(p.xy, vec2(0.0))) || any(greaterThan(p.xy, vec2(1.0))))
    return 1.0;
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

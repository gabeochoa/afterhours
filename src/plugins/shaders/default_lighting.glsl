uniform vec3 lightDir;     // direction the light travels, world space
uniform vec3 lightColor;
uniform vec3 ambientColor;
uniform vec3 fogColor;
uniform float fogNear;     // fog starts here...
uniform float fogFar;      // ...and is solid here; fogFar <= fogNear is off
vec3 lighting(vec3 albedo, vec3 world_pos, vec3 world_normal) {
  float diffuse = max(dot(world_normal, -normalize(lightDir)), 0.0);
#ifdef AH_SHADOW_MAP
  // Only the direct light is shadowed. Ambient and fog stay, which is
  // why the factor is applied here rather than to the finished colour.
  diffuse *= afterhours_shadow_factor(world_pos, world_normal);
#endif
  vec3 lit = albedo * (ambientColor + lightColor * diffuse);
  if (fogFar <= fogNear) return lit;
  float fog = clamp((distance(world_pos, camPos) - fogNear) / (fogFar - fogNear),
                    0.0, 1.0);
  return mix(lit, fogColor, fog);
}

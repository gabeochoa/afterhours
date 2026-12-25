uniform vec3 lightDir; // world space, direction of travel
uniform vec3 lightColor;
uniform vec3 ambientColor;
uniform vec3 fogColor;
uniform float fogNear;
uniform float fogFar; // fogFar <= fogNear is off
vec3 lighting(vec3 albedo, vec3 world_pos, vec3 world_normal) {
  float diffuse = max(dot(world_normal, -normalize(lightDir)), 0.0);
  vec3 lit = albedo * (ambientColor + lightColor * diffuse);
  if (fogFar <= fogNear) return lit;
  float fog = clamp((distance(world_pos, camPos) - fogNear) / (fogFar - fogNear),
                    0.0, 1.0);
  return mix(lit, fogColor, fog);
}

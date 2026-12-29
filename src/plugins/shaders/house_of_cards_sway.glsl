uniform float ahSwayTime;
uniform float ahSwayStrength;
uniform float ahSwayAmplitude;
uniform float ahSwayPhase;
vec3 card_vertex_offset(vec3 p, float height_weight, vec3 world_center,
                        vec3 right, vec3 up) {
  // Smoothstepped, so the bottom of a card stays planted and the crown does
  // the moving. The phase comes from where the card stands, which makes it
  // deterministic: the same grove at the same time always looks the same,
  // and neighbours still don't move in lockstep.
  float w = height_weight * height_weight * (3.0 - 2.0 * height_weight);
  float phase = ahSwayPhase + world_center.x * 0.4 + world_center.z * 0.3;
  float sway = (sin(ahSwayTime * 1.2 + phase) * 0.65 +
                sin(ahSwayTime * 0.7 + phase * 2.1) * 0.35) *
               ahSwayStrength * ahSwayAmplitude * w;
  return right * sway - up * sway * 0.4;
}

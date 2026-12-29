#version 330
in vec2 fragTexCoord;
uniform sampler2D texture0;
out vec4 finalColor;
void main() {
  // Alpha-tested, so a foliage quad casts leaves rather than its quad.
  if (texture(texture0, fragTexCoord).a < 0.1) discard;
  finalColor = vec4(vec3(gl_FragCoord.z), 1.0);
}

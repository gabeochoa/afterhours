#version 330
in vec3 worldPos;
uniform vec3 center;
uniform vec3 viewDir;
uniform float radius;
out vec4 finalColor;
void main() {
  float h = dot(worldPos - center, viewDir) / (2.0 * radius) + 0.5;
  finalColor = vec4(h, h, h, 1.0);
}

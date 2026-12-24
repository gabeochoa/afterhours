#version 330
in vec3 normal;
out vec4 finalColor;
void main() { finalColor = vec4(normalize(normal) * 0.5 + 0.5, 1.0); }

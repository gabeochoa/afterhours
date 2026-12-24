#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in mat4 instanceTransform;
in vec4 instanceTint;
uniform mat4 mvp;
out vec2 fragTexCoord;
out vec4 fragTint;
void main() {
  fragTexCoord = vertexTexCoord;
  fragTint = instanceTint;
  gl_Position = mvp * instanceTransform * vec4(vertexPosition, 1.0);
}

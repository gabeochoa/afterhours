in vec3 vertexPosition;
in mat4 instanceTransform;
uniform mat4 mvp;
uniform vec3 camPos;
#ifndef ATLAS
uniform vec3 center;
uniform float radius;
#endif
out vec3 fragPos;
flat out vec3 fragCam;
flat out mat4 fragModel;    // for lighting: model space to world
flat out mat3 fragNormalMat;
flat out float fragReceivesShadow;
#ifdef ATLAS
uniform int atlasCols;
flat out vec2 fragCell;
flat out float fragRadius;
#endif

vec3 up_for(vec3 d) { return abs(d.y) > 0.999 ? vec3(0, 0, 1) : vec3(0, 1, 0); }

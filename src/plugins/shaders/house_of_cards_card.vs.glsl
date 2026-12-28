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
#ifdef ATLAS
uniform int atlasCols;
flat out vec2 fragCell;
flat out float fragRadius;
#endif

vec3 up_for(vec3 d) { return abs(d.y) > 0.999 ? vec3(0, 0, 1) : vec3(0, 1, 0); }

void main() {
  mat4 model = instanceTransform;
#ifdef ATLAS
  // See Atlas in house_of_cards.h: the spare row carries cell and radius,
  // and the bake centre is already folded into the matrix, so the card is
  // centred on the origin here.
  float cell = instanceTransform[0][3];
  float radius = instanceTransform[1][3];
  vec3 center = vec3(0.0);
  model[0][3] = 0.0;
  model[1][3] = 0.0;
  model[2][3] = 0.0;
  model[3][3] = 1.0;
  fragCell = vec2(mod(cell, float(atlasCols)), floor(cell / float(atlasCols)));
  fragRadius = radius;
#endif
  fragModel = model;
  fragNormalMat = transpose(inverse(mat3(model)));
  // Everything below is in the model's own space, where the bake happened.
  vec3 cam = (inverse(model) * vec4(camPos, 1.0)).xyz;
  vec3 to = cam - center;
  float dist = length(to);
  vec3 d = to / dist;
  vec3 r = normalize(cross(up_for(d), d));
  vec3 u = cross(d, r);
  // The quad sits in the plane through the centre, grown to cover the
  // bounding sphere's silhouette from this distance.
  float half_size = radius * dist /
                    sqrt(max(dist * dist - radius * radius, 0.01 * radius * radius));
  // GenMeshPlane lies in XZ facing +Y; x -> r, z -> -u keeps it facing us.
  vec3 p = center + (vertexPosition.x * r - vertexPosition.z * u) * half_size;
  fragPos = p;
  fragCam = cam;
  gl_Position = mvp * model * vec4(p, 1.0);
}

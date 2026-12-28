#version 330
in vec3 vertexPosition;
in mat4 instanceTransform;
uniform mat4 mvp;
uniform vec3 camPos;
uniform vec3 center;
uniform float radius;
out vec3 fragPos;
flat out vec3 fragCam;
flat out mat4 fragModel;    // for lighting: model space to world
flat out mat3 fragNormalMat;

vec3 up_for(vec3 d) { return abs(d.y) > 0.999 ? vec3(0, 0, 1) : vec3(0, 1, 0); }

void main() {
  fragModel = instanceTransform;
  fragNormalMat = transpose(inverse(mat3(instanceTransform)));
  // Everything below is in the model's own space, where the bake happened.
  vec3 cam = (inverse(instanceTransform) * vec4(camPos, 1.0)).xyz;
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
  gl_Position = mvp * instanceTransform * vec4(p, 1.0);
}

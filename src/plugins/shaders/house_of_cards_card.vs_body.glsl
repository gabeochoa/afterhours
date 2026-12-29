void main() {
  // The spare bottom row isn't part of the transform. An atlas instance
  // keeps its cell and radius there (see Atlas in house_of_cards.h), and
  // either kind keeps shadow flags in m11: 1 casts, 2 receives. An ordinary
  // transform has zeros there, so stripping the row leaves it as it was.
  mat4 model = instanceTransform;
  float flags = instanceTransform[2][3];
#ifdef ATLAS
  // The bake centre is already folded into the matrix, so the card is
  // centred on the origin here.
  float cell = instanceTransform[0][3];
  float radius = instanceTransform[1][3];
  vec3 center = vec3(0.0);
  fragCell = vec2(mod(cell, float(atlasCols)), floor(cell / float(atlasCols)));
  fragRadius = radius;
#endif
  model[0][3] = 0.0;
  model[1][3] = 0.0;
  model[2][3] = 0.0;
  model[3][3] = 1.0;
  fragReceivesShadow = mod(floor(flags / 2.0), 2.0);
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
  // Height in the model's own space, 0 at the bottom of its bounding sphere
  // and 1 at the top, so a hook can keep bases planted.
  float height_weight =
      clamp((p.y - (center.y - radius)) / (2.0 * radius), 0.0, 1.0);
  vec3 world_center = (model * vec4(center, 1.0)).xyz;
  vec3 offset = card_vertex_offset(p, height_weight, world_center, r, u);
  // fragPos stays where the bake was. The quad is only a window the fragment
  // shader casts a ray through, so moving both together would move nothing
  // you can see; moving the vertex alone is what bends the image.
  fragPos = p;
  fragCam = cam;
  gl_Position = mvp * model * vec4(p + offset, 1.0);
}

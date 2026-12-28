vec3 up_for(vec3 d) { return abs(d.y) > 0.999 ? vec3(0, 0, 1) : vec3(0, 1, 0); }
vec2 sgn(vec2 v) { return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0); }

vec3 octa_decode(vec2 uv) {
  vec2 p = uv * 2.0 - 1.0;
  vec3 n = vec3(p.x, 1.0 - abs(p.x) - abs(p.y), p.y);
  if (n.y < 0.0) n.xz = (1.0 - abs(n.zx)) * sgn(n.xz);
  return normalize(n);
}

vec2 octa_encode(vec3 d) {
  d /= abs(d.x) + abs(d.y) + abs(d.z);
  vec2 p = d.xz;
  if (d.y < 0.0) p = (1.0 - abs(d.zx)) * sgn(d.xz);
  return p * 0.5 + 0.5;
}

vec3 view_dir(int k) {
  return octa_decode(vec2(k % grid, k / grid) / float(grid - 1));
}

// Premultiplied colour of the eye ray as baked view k saw it, and where it
// hit (model space) and the normal there. The nearest views are close to the
// camera direction, so a few fixed-point steps converge: intersect the ray
// with the plane at height h along dk, move h to the baked depth there, and
// go again.
vec4 sample_view(int k, vec3 O, vec3 D, out vec3 hit, out vec3 n) {
  hit = vec3(0.0);
  n = vec3(0.0);
  vec3 dk = view_dir(k);
  vec3 rk = normalize(cross(up_for(dk), dk));
  vec3 uk = cross(dk, rk);
  vec2 origin = vec2(k % grid, k / grid);
  float ht = 0.5 / float(tile);
  float denom = dot(D, dk);
  if (abs(denom) < 1e-4) return vec4(0.0);
  float h = 0.0;
  vec2 uv = vec2(0.0);
  vec3 X = vec3(0.0);
  for (int s = 0; s <= steps; s++) {
    float t = (h - dot(O - center, dk)) / denom;
    X = O + t * D - center;
    uv = vec2(0.5 + dot(X, rk) / (2.0 * radius), 0.5 - dot(X, uk) / (2.0 * radius));
    if (s == steps) break;
    vec2 a = card_uv(origin, uv, ht);
    h = (texture(depthTex, a).r - 0.5) * 2.0 * radius;
  }
  if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return vec4(0.0);
  vec2 a = card_uv(origin, uv, ht);
  vec4 c = texture(texture0, a);
  hit = center + X;
#ifdef LIT
  // A view that contributes nothing doesn't get its normal fetched.
  if (c.a > 0.0) n = texture(normalTex, a).rgb * 2.0 - 1.0;
#endif
  return vec4(c.rgb * c.a, c.a);
}

void main() {
#ifdef ATLAS
  center = vec3(0.0);
  radius = fragRadius;
#endif
  vec3 O = fragCam;
  vec3 D = normalize(fragPos - fragCam);
  // The quad is the bounding sphere's square, so its corners -- a fifth of
  // its pixels, before overlap -- hold nothing the three views could find.
  // One ray-sphere test drops them ahead of nine or more texture fetches.
  vec3 oc = O - center;
  float b = dot(oc, D);
  if (b * b - (dot(oc, oc) - radius * radius) < 0.0) discard;
  vec3 v = normalize(fragCam - center);
  // The camera direction lands in one cell of the view grid; blend the
  // three corners of the triangle it falls in.
  vec2 g = octa_encode(v) * float(grid - 1);
  vec2 cell = min(floor(g), vec2(grid - 2));
  vec2 f = g - cell;
  int i = int(cell.x), j = int(cell.y);
  int k0, k1, k2;
  vec3 w;
  if (f.x + f.y < 1.0) {
    k0 = j * grid + i; k1 = j * grid + i + 1; k2 = (j + 1) * grid + i;
    w = vec3(1.0 - f.x - f.y, f.x, f.y);
  } else {
    k0 = (j + 1) * grid + i + 1; k1 = (j + 1) * grid + i; k2 = j * grid + i + 1;
    w = vec3(f.x + f.y - 1.0, 1.0 - f.x, 1.0 - f.y);
  }
  vec3 h0, h1, h2, n0, n1, n2;
  vec4 c0 = sample_view(k0, O, D, h0, n0);
  vec4 c1 = sample_view(k1, O, D, h1, n1);
  vec4 c2 = sample_view(k2, O, D, h2, n2);
  vec4 c = w.x * c0 + w.y * c1 + w.z * c2;
#ifdef AH_CARD_ALPHA_TO_COVERAGE
  // The baked alpha is coverage already: an edge texel is antialiased by
  // the bilinear fetch and again by the view blend. Handing it to the
  // multisample mask keeps the depth binary per sample, which is what an
  // alpha test was buying, without the hard stair it charged for it.
  if (c.a < 0.02) discard;
  // Coverage and a swap compose rather than fight: a dithered pixel that
  // survives keeps its edge coverage, while a cross-fade scales it.
  float out_alpha = c.a * colDiffuse.a * (lodDither == 0 ? lodAlpha : 1.0);
#else
  if (c.a < 0.5) discard;
  float out_alpha = lodDither == 0 ? lodAlpha : 1.0;
#endif
  lod_discard_dithered(lodAlpha);
  vec3 albedo = (c.rgb / c.a) * colDiffuse.rgb;
  // Blend hit points the way the colours were: lighting wants one, and so
  // does sitting inside somebody else's blob shadow.
  vec3 hit = (w.x * c0.a * h0 + w.y * c1.a * h1 + w.z * c2.a * h2) / c.a;
  vec3 world_pos = (fragModel * vec4(hit, 1.0)).xyz;
#ifdef AH_CARD_DEPTH_ONLY
  // The quad faces the light, so its own depth is a plane through the
  // centre: a tree would shadow the ground as if it were flat and at the
  // wrong distance. The baked depth says where the surface was, so that
  // is what goes in the map.
  vec4 clip = ahLightVP * vec4(world_pos, 1.0);
  gl_FragDepth = clip.z / clip.w * 0.5 + 0.5;
  finalColor = vec4(1.0);
#else
#ifdef LIT
  vec3 n = w.x * c0.a * n0 + w.y * c1.a * n1 + w.z * c2.a * n2;
  vec3 world_normal = normalize(fragNormalMat * n);
  vec3 lit = lighting(albedo, world_pos, world_normal);
#else
  vec3 lit = albedo;
#endif
  finalColor = vec4(lit * ah_blob_shadow_factor(world_pos), out_alpha);
#endif
}

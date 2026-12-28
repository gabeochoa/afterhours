in vec3 fragPos;
flat in vec3 fragCam;
flat in mat4 fragModel;
flat in mat3 fragNormalMat;
flat in float fragReceivesShadow;
uniform sampler2D texture0; // colour atlas
uniform sampler2D depthTex;
uniform sampler2D normalTex;
uniform vec3 camPos;
uniform vec4 colDiffuse;
#ifdef ATLAS
flat in vec2 fragCell;
flat in float fragRadius;
uniform int atlasCols;
uniform int atlasRows;
// Set from the instance at the top of main, so the body reads the same two
// names in both modes.
vec3 center;
float radius;
#else
uniform vec3 center;
uniform float radius;
#endif
uniform int grid;
uniform int tile;
uniform int steps;
uniform float lodAlpha; // swap alpha, or its t when dithering
// Blob shadows a receiving card can sit in: centre and radii, then alpha.
// Count 0, which is the default, costs the loop nothing.
uniform vec4 ahBlobShadow[16];  // x, y, z, alpha
uniform vec2 ahBlobRadii[16];
uniform int ahBlobCount;
uniform float ahBlobReceiveHeight;
out vec4 finalColor;

float ah_blob_shadow_factor(vec3 world_pos) {
  if (fragReceivesShadow < 0.5 || ahBlobCount == 0) return 1.0;
  float factor = 1.0;
  for (int i = 0; i < 16; i++) {
    if (i >= ahBlobCount) break;
    vec2 d = (world_pos.xz - ahBlobShadow[i].xz) / max(ahBlobRadii[i], vec2(0.001));
    float inside = clamp(1.0 - dot(d, d), 0.0, 1.0);
    // A blob is a ground projection, so it fades out up the card instead of
    // painting a dark stripe to the crown.
    float up = clamp(1.0 - (world_pos.y - ahBlobShadow[i].y) /
                               max(ahBlobReceiveHeight, 0.001),
                     0.0, 1.0);
    factor *= 1.0 - ahBlobShadow[i].w * inside * up;
  }
  return factor;
}
#ifdef AH_CARD_DEPTH_ONLY
uniform mat4 ahLightVP;
#endif

// Where a view texel lives. Clamping inside the view is what stops bilinear
// filtering bleeding in the neighbouring view, or the neighbouring model.
vec2 card_uv(vec2 origin, vec2 uv, float ht) {
  vec2 view = origin + clamp(uv, ht, 1.0 - ht);
#ifdef ATLAS
  return (fragCell * float(grid) + view) /
         vec2(float(atlasCols * grid), float(atlasRows * grid));
#else
  return view / float(grid);
#endif
}

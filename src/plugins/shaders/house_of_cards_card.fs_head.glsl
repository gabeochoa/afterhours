in vec3 fragPos;
flat in vec3 fragCam;
flat in mat4 fragModel;
flat in mat3 fragNormalMat;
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
out vec4 finalColor;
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

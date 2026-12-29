// 4x4 Bayer pattern on gl_FragCoord, shared by the instancing shader and
// the house_of_cards card shader: both halves of a dithered LOD swap have
// to agree on which pixels are whose, so there is one copy of the pattern.
uniform int lodDither;
float lod_bayer() {
  int m[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
  int x = int(gl_FragCoord.x) % 4;
  int y = int(gl_FragCoord.y) % 4;
  return (float(m[y * 4 + x]) + 0.5) / 16.0;
}
void lod_discard_dithered(float t) {
  if (lodDither == 1 && lod_bayer() >= t) discard;
  if (lodDither == 2 && lod_bayer() < t) discard;
}

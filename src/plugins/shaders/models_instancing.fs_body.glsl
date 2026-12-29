void main() {
  // Dithered, the tint's alpha is the swap's t rather than a blend factor,
  // and the pixel that survives draws opaque.
  lod_discard_dithered(fragTint.a);
  vec4 tint = vec4(fragTint.rgb, lodDither == 0 ? fragTint.a : 1.0);
  finalColor = texture(texture0, fragTexCoord) * colDiffuse * tint;
}

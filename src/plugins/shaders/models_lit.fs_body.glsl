void main() {
  vec4 albedo = texture(texture0, fragTexCoord) * colDiffuse * fragColor;
  finalColor = vec4(lighting(albedo.rgb, fragPos, normalize(fragNormal)), albedo.a);
}

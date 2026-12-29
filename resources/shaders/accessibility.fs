#version 330

in vec2 fragTexCoord;
in vec4 fragColor;

uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec3 colorRow0;
uniform vec3 colorRow1;
uniform vec3 colorRow2;
uniform float contrast;

out vec4 finalColor;

vec3 toLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)),
               step(0.04045, c));
}

vec3 toSrgb(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055,
               step(0.0031308, c));
}

void main() {
    vec4 source = texture(texture0, fragTexCoord);
    vec3 linear = toLinear(source.rgb);
    vec3 mapped = vec3(dot(colorRow0, linear), dot(colorRow1, linear),
                       dot(colorRow2, linear));
    vec3 encoded = toSrgb(mapped);
    encoded = clamp((encoded - 0.5) * contrast + 0.5, 0.0, 1.0);
    finalColor = vec4(encoded, source.a) * colDiffuse * fragColor;
}

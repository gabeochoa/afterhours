in vec3 fragPos;
flat in vec3 fragCam;
flat in mat4 fragModel;
flat in mat3 fragNormalMat;
uniform sampler2D texture0; // colour atlas
uniform sampler2D depthTex;
uniform sampler2D normalTex;
uniform vec3 camPos;
uniform vec4 colDiffuse;
uniform vec3 center;
uniform float radius;
uniform int grid;
uniform int tile;
uniform int steps;
out vec4 finalColor;
#ifdef AH_CARD_DEPTH_ONLY
uniform mat4 ahLightVP;
#endif

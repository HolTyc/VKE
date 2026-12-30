#version 450
#extension GL_GOOGLE_include_directive : require
#include "lighting.glsl"

// basic.frag with textures laid out in world space, so that stretched cubes
// make walls without stretched textures. "Tiling" is repeats per unit. Meant
// for things that do not move.

layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor;

layout(location = 0) out vec4 outColor;

void main() {
    vec3 N = normalize(fragNormal);
    vec3 side = abs(N);
    vec2 uv = side.x > side.y && side.x > side.z ? vec2(fragWorldPos.z, -fragWorldPos.y)
              : side.y > side.z ? fragWorldPos.xz : vec2(fragWorldPos.x, -fragWorldPos.y);
    vec3 albedo = push.albedo.rgb * fragColor * texture(albedoTex, uv * push.params.z).rgb;
    outColor = vec4(display(shade(albedo, fragWorldPos, N, N)), push.albedo.a);
}

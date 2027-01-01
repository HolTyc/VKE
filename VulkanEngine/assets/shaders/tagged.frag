#version 450
#extension GL_GOOGLE_include_directive : require
#include "lighting.glsl"

layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor;
layout(location = 3) in vec2 fragUV;

layout(location = 0) out vec4 outColor;

layout(location = 1) out vec4 outData;

void main() {
    vec2 uv = fragUV * push.params.z;
    vec4 texel = texture(albedoTex, uv);
    vec3 N = normalize(fragNormal);
    vec3 bent = bumped(N, fragWorldPos, uv);
    if (texel.a < push.params.w) discard;
    outData = vec4(N, round(push.params.x)); // use shininess as a test tag
    vec3 albedo = push.albedo.rgb * fragColor * texel.rgb;
    outColor = vec4(display(shade(albedo, fragWorldPos, N, bent)), push.albedo.a * texel.a);
}

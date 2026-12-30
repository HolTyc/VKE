#version 450
// Things that shine by themselves: flames. The upper part is more orange, the edge softer.
#extension GL_GOOGLE_include_directive : require
#include "lighting.glsl"
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor;
layout(location = 3) in vec2 fragUV;
layout(location = 0) out vec4 outColor;
void main() {
    float facing = clamp(dot(normalize(fragNormal), normalize(ubo.camPos.xyz - fragWorldPos)), 0.0, 1.0);
    vec3 core = mix(fragColor, vec3(1.0, .74, .36), pow(facing, 5.0));
    outColor = vec4(display(core * (.55 + .75 * facing)), push.albedo.a * smoothstep(0.0, .55, facing));
}

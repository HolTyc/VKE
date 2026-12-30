#version 450
#extension GL_GOOGLE_include_directive : require
#include "vke.glsl"

// basic.vert for many copies of a mesh in one draw: each has its own pose and
// tint. push.model is unused, and push.albedo holds only the alpha.

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec2 inUV;
layout(location = 4) in mat4 inModel;
layout(location = 8) in vec4 inTint;

layout(location = 0) out vec3 fragWorldPos;
layout(location = 1) out vec3 fragNormal;
layout(location = 2) out vec3 fragColor;
layout(location = 3) out vec2 fragUV;

void main() {
    vec4 worldPos = inModel * vec4(inPosition, 1.0);
    fragWorldPos  = worldPos.xyz;
    fragNormal    = normalize(mat3(transpose(inverse(inModel))) * inNormal);
    fragColor     = inColor * inTint.rgb;
    fragUV        = inUV;
    gl_Position   = ubo.proj * ubo.view * worldPos;
}

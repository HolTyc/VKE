#version 450
#extension GL_GOOGLE_include_directive : require
#include "vke.glsl"

// basic.vert plus linear-blend skinning. Locations 4/5 come from the second
// vertex buffer (SkinVertex); set 1 binding 0 is the per-draw bone palette
// (dynamic UBO offset). The joints[] size must match vke::MAX_JOINTS.

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec2 inUV;
layout(location = 4) in uvec4 inJoints;
layout(location = 5) in vec4 inWeights;

layout(location = 0) out vec3 fragWorldPos;
layout(location = 1) out vec3 fragNormal;
layout(location = 2) out vec3 fragColor;
layout(location = 3) out vec2 fragUV;

layout(set = 1, binding = 0) uniform Bones {
    mat4 joints[64];
} bones;

void main() {
    mat4 skin = inWeights.x * bones.joints[inJoints.x] +
                inWeights.y * bones.joints[inJoints.y] +
                inWeights.z * bones.joints[inJoints.z] +
                inWeights.w * bones.joints[inJoints.w];

    vec4 worldPos = push.model * (skin * vec4(inPosition, 1.0));
    fragWorldPos  = worldPos.xyz;
    fragNormal    = normalize(mat3(transpose(inverse(push.model))) * (mat3(skin) * inNormal));
    fragColor     = inColor;
    fragUV        = inUV;
    gl_Position   = ubo.proj * ubo.view * worldPos;
}

#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 4) in uvec4 inJoints;
layout(location = 5) in vec4 inWeights;

struct Light {
    vec4 position;
    vec4 color;
    vec4 direction;
    vec4 cone;
};

layout(set = 0, binding = 0) uniform GlobalUBO {
    mat4 view;
    mat4 proj;
    vec4 camPos;
    vec4 ambient;
    Light lights[8];
    int lightCount;
    mat4 shadowViewProj;
    vec4 shadowParams;
} ubo;

layout(set = 1, binding = 0) uniform Bones {
    mat4 joints[64];
} bones;

layout(push_constant) uniform Push {
    mat4 model;
} push;

void main() {
    mat4 skin = inWeights.x * bones.joints[inJoints.x] +
                inWeights.y * bones.joints[inJoints.y] +
                inWeights.z * bones.joints[inJoints.z] +
                inWeights.w * bones.joints[inJoints.w];
    gl_Position = ubo.shadowViewProj * push.model * skin * vec4(inPosition, 1.0);
}

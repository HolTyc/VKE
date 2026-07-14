#version 450

layout(location = 0) in vec3 inPosition;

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

layout(push_constant) uniform Push {
    mat4 model;
} push;

void main() {
    gl_Position = ubo.shadowViewProj * push.model * vec4(inPosition, 1.0);
}

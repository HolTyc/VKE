#version 450

// An ellipse in the portal's XY plane. Uses the unit plane mesh (XZ).
layout(location = 0) in vec3 inPosition;
layout(location = 0) out vec2 fragAt; // -1..1 across the opening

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
} ubo;

layout(push_constant) uniform Push {
    mat4 model;
    vec4 albedo; // rgb = rim, a = 1 when there is a view to show
    vec4 params; // x = time
} push;

void main() {
    fragAt = vec2(inPosition.x, -inPosition.z) * 2.0;
    gl_Position = ubo.proj * ubo.view * push.model * vec4(inPosition.x, -inPosition.z, 0.0, 1.0);
}

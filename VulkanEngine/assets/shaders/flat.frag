#version 450

// Only the material's color, for telling entities apart (vke shot --ids).

layout(location = 0) out vec4 outColor;

layout(push_constant) uniform Push {
    mat4 model;
    vec4 albedo;
    vec4 params;
} push;

void main() {
    outColor = vec4(push.albedo.rgb, 1.0);
}

#version 450
// A round shadow without blending: an ordered pattern leaves out pixels.
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor;
layout(location = 3) in vec2 fragUV;
layout(location = 0) out vec4 outColor;
struct Light { vec4 position; vec4 color; vec4 direction; vec4 cone; };
layout(set = 0, binding = 0) uniform GlobalUBO {
    mat4 view; mat4 proj; vec4 camPos; vec4 ambient; Light lights[8]; int lightCount;
} ubo;
layout(push_constant) uniform Push { mat4 model; vec4 albedo; vec4 params; } push;
void main() {
    float r = length(fragUV * 2.0 - 1.0);
    ivec2 p = ivec2(gl_FragCoord.xy) & 3;
    const float bayer[16] = float[](0., 8., 2., 10., 12., 4., 14., 6., 3., 11., 1., 9., 15., 7., 13., 5.);
    if ((1.0 - smoothstep(0.15, 1.0, r)) * push.params.y * 16.0 <= bayer[p.y * 4 + p.x] + 0.5) discard;
    outColor = vec4(0.02, 0.02, 0.05, 1.0);
}

#version 450
// Shapes the strip from its UVs (x along the loop, y across). Turning the band
// around its own middle line gives a new Moebius strip at every moment, so it
// can roll through itself without an end.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec2 inUV;
layout(location = 0) out vec3 fragWorldPos;
layout(location = 1) out vec3 fragNormal;
layout(location = 2) out vec3 fragColor;
layout(location = 3) out vec2 fragUV;
struct Light { vec4 position; vec4 color; vec4 direction; vec4 cone; };
layout(set = 0, binding = 0) uniform GlobalUBO {
    mat4 view; mat4 proj; vec4 camPos; vec4 ambient; Light lights[8]; int lightCount;
} ubo;
layout(push_constant) uniform Push { mat4 model; vec4 albedo; vec4 params; } push;
const float radius = 0.047, width = 0.040;
vec3 strip(vec2 uv) {
    float phase = push.params.x, energy = push.params.y;
    float a = 6.2831853 * uv.x, turn = a * 0.5 + phase;
    float wide = width * (1.0 + 0.5 * energy), r = radius * (1.0 + 0.10 * energy * sin(a * 3.0 + phase * 4.0));
    vec3 outward = vec3(cos(a), sin(a), 0.0);
    return outward * r + (uv.y - 0.5) * wide * (cos(turn) * outward + sin(turn) * vec3(0.0, 0.0, 1.0));
}
void main() {
    vec3 p = strip(inUV);
    vec3 along = strip(inUV + vec2(0.002, 0.0)) - p, across = strip(inUV + vec2(0.0, 0.01)) - p;
    vec4 world = push.model * vec4(p, 1.0);
    fragWorldPos = world.xyz;
    fragNormal = normalize(mat3(transpose(inverse(push.model))) * cross(along, across));
    fragColor = vec3(push.params.xy, 0.0);
    fragUV = inUV;
    gl_Position = ubo.proj * ubo.view * world;
}

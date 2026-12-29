#version 450
// Lazy bubbles. "Shininess" is the time.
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
    vec2 p = fragWorldPos.xz;
    float t = push.params.x;
    p += 0.35 * vec2(sin(p.y * 1.3 + t * 0.7), cos(p.x * 1.1 - t * 0.6));
    float d = 9.0;
    for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) {
        vec2 c = floor(p) + vec2(x, y);
        vec2 h = fract(sin(vec2(dot(c, vec2(127.1, 311.7)), dot(c, vec2(269.5, 183.3)))) * 43758.5);
        d = min(d, length(p - c - 0.5 - 0.4 * sin(t * (0.5 + h.x) + 6.28 * h)));
    }
    vec3 c = mix(vec3(0.95, 0.42, 0.85), push.albedo.rgb, smoothstep(0.05, 0.62, d));
    c += 0.35 * smoothstep(0.13, 0.10, d);
    outColor = vec4(pow(c * (0.85 + 0.15 * sin(t + p.x)), vec3(1.0 / 2.2)), 1.0);
}

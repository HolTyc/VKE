#version 450
// Smooth painted plastic: soft light from above, a sheen and a bright rim. The
// vertex colors carry the paint and the baked contact shading.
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
    vec3 V = normalize(ubo.camPos.xyz - fragWorldPos), N = normalize(fragNormal);
    if (dot(N, V) < 0.0) N = -N;
    vec3 paint = push.albedo.rgb * fragColor;
    vec3 result = paint * mix(vec3(0.20, 0.17, 0.24), vec3(0.42, 0.46, 0.56), N.y * 0.5 + 0.5);
    for (int i = 0; i < ubo.lightCount; ++i) {
        Light l = ubo.lights[i];
        vec3 L = normalize(-l.direction.xyz);
        float power = l.color.w;
        if (l.position.w > 0.5) {
            vec3 to = l.position.xyz - fragWorldPos;
            float d = length(to), k = clamp(1.0 - d * d / (l.direction.w * l.direction.w), 0.0, 1.0);
            L = to / max(d, 1e-4);
            power *= k * k;
        }
        float wrap = clamp(dot(N, L) * 0.8 + 0.2, 0.0, 1.0);
        float shine = pow(max(dot(N, normalize(L + V)), 0.0), max(push.params.x, 1.0)) * push.params.y;
        result += (paint * wrap + shine * 0.6) * l.color.rgb * power;
    }
    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.5);
    result += rim * mix(vec3(0.16, 0.18, 0.24), paint, 0.4) * 0.55;
    outColor = vec4(pow(result / (1.0 + result * 0.28), vec3(1.0 / 2.2)), 1.0);
}

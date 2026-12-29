#version 450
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
    vec3 V = normalize(ubo.camPos.xyz - fragWorldPos);
    float facing = abs(dot(normalize(fragNormal), V)), phase = fragColor.x, energy = fragColor.y;
    // The far end joins up mirrored, so patterns must look the same from both edges.
    float middle = abs(fragUV.y - 0.5) * 2.0;
    float flow = 0.5 + 0.5 * sin(6.2831853 * (fragUV.x * 5.0) - phase * 3.0 + middle * 1.5);
    vec3 c = push.albedo.rgb;
    vec3 band = mix(c * 0.28 + vec3(0.03, 0.03, 0.08), c, smoothstep(0.35, 0.75, flow));
    band = mix(band, vec3(1.0), smoothstep(0.80, 0.98, middle) * 0.75);
    band *= 0.55 + 0.55 * facing;
    band += c * energy * 0.9;
    outColor = vec4(pow(band, vec3(1.0 / 2.2)), 1.0);
}

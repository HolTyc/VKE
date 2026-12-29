#version 450
// Unlit light sources: eyes, lamps, buttons. "Specular" is the brightness.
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
    float facing = abs(dot(normalize(fragNormal), V));
    vec3 c = push.albedo.rgb * push.params.y;
    outColor = vec4(pow(mix(c * 0.72, c + 0.25 * push.params.y, facing * facing), vec3(1.0 / 2.2)), 1.0);
}

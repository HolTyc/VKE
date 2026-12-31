#version 450

layout(push_constant) uniform Push {
    mat4 viewProjection;
    vec4 light;
    vec4 color;
    vec4 cone;
} push;

layout(location = 0) in vec2 vWorld;
layout(location = 0) out vec4 outLight;

void main() {
    // The same falloff as in lighting.glsl.
    vec2 way = vWorld - push.light.xy;
    float reach = clamp(1.0 - dot(way, way) / (push.light.z * push.light.z), 0.0, 1.0);
    reach *= reach;
    if (push.cone.w >= -1.0)
        reach *= smoothstep(push.cone.w, max(push.cone.z, push.cone.w + 1e-4), dot(way, push.cone.xy) / max(length(way), 1e-4));
    outLight = vec4(push.color.rgb * reach, push.color.a);
}

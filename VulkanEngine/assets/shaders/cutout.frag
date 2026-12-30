#version 450
#extension GL_GOOGLE_include_directive : require
#include "vke.glsl"

// Shadows of leaves and fences: only the alpha of the texture matters.
layout(location = 3) in vec2 fragUV;
layout(set = 2, binding = 0) uniform sampler2D albedoTex;

void main() {
    if (texture(albedoTex, fragUV * push.params.z).a < push.params.w) discard;
}

#version 450

// One light of a 2D scene, and the shadows it leaves. See SpriteLights.cpp.
layout(location = 0) in vec3 inPosition; // z = 1 for a place, 0 for a direction without an end

layout(push_constant) uniform Push {
    mat4 viewProjection;
    vec4 light; // position, range
    vec4 color; // its light, and the alpha that marks what is lit
    vec4 cone;  // direction, cosines of the inner and outer angle
} push;

layout(location = 0) out vec2 vWorld;

void main() {
    gl_Position = push.viewProjection * vec4(inPosition.xy, 0.0, inPosition.z);
    vWorld = inPosition.xy;
}

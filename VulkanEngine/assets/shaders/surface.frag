#version 450
#extension GL_GOOGLE_include_directive : require
#include "surface.glsl"
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(push_constant) uniform Filter { vec4 timeRes, params, camera; } fx;
void main() {
    bool reversed = fx.camera.w > 0.5;
    float depth;
    vec4 data = surfaceAt(ivec2(gl_FragCoord.xy), depth, reversed);
    // Diagnostic view: tag, depth proximity and original blue channel.
    outColor = vec4(data.a / 255.0, reversed ? depth : 1.0 - depth, texture(scene, uv).b, 1);
}

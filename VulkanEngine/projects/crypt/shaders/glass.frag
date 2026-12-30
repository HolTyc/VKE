#version 450
// Stained glass with the moon behind it.
#extension GL_GOOGLE_include_directive : require
#include "lighting.glsl"
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor;
layout(location = 3) in vec2 fragUV;
layout(location = 0) out vec4 outColor;
void main() {
    vec4 pane = texture(albedoTex, fragUV);
    if (pane.a < .02) discard;
    outColor = vec4(display(pane.rgb * pane.rgb * fragColor), pane.a * push.albedo.a);
}

#version 450
// Black water: slow ripples that catch the lights, clearer when seen from above.
#extension GL_GOOGLE_include_directive : require
#include "lighting.glsl"
#include "mist.glsl"
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor;
layout(location = 3) in vec2 fragUV;
layout(location = 0) out vec4 outColor;
// There is no time in a material, so a script slides the texture scale: params.z carries seconds.
vec2 wave(vec2 p, float t) {
    vec2 g = vec2(0);
    float a = .9, f = 1.1;
    for (int i = 0; i < 5; ++i) {
        float r = float(i) * 2.4 + .6; vec2 d = vec2(cos(r), sin(r));
        g += d * cos(dot(p, d) * f + t * (.7 + .25 * float(i))) * a * .05; f *= 1.75; a *= .8;
    }
    return g;
}
void main() {
    float t = push.params.z;
    vec2 g = wave(fragWorldPos.xz, t);
    vec3 N = normalize(vec3(-g.x, 1.0, -g.y));
    vec3 V = normalize(ubo.camPos.xyz - fragWorldPos);
    float fresnel = .04 + .96 * pow(1.0 - max(dot(N, V), 0.0), 5.0);
    vec3 color = shade(vec3(.010, .030, .034), fragWorldPos, N, vec3(0, 1, 0));
    color += vec3(.03, .06, .07) * fresnel;
    outColor = vec4(display(mist(color, fragWorldPos)), clamp(.55 + fresnel, 0.0, .96));
}

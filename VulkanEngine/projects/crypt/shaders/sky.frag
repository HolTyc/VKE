#version 450
// The sky on a dome. The material's tint says how much morning there is: black is night, white is dawn.
#extension GL_GOOGLE_include_directive : require
#include "lighting.glsl"
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor;
layout(location = 3) in vec2 fragUV;
layout(location = 0) out vec4 outColor;
float hash(vec3 p) { return fract(sin(dot(p, vec3(12.99, 78.23, 37.72))) * 43758.55); }
void main() {
    vec3 d = normalize(fragWorldPos - ubo.camPos.xyz);
    float up = max(d.y, 0.0), dawn = fragColor.r;
    vec3 night = mix(vec3(.030, .055, .075), vec3(.004, .008, .020), pow(up, .5));
    vec3 cell = floor(d * 90.0); float s = hash(cell);
    if (s > .985) night += vec3(.8, .85, 1.0) * smoothstep(.45, .0, length(fract(d * 90.0) - .5)) * (s - .985) * 60.0 * smoothstep(.02, .3, up);
    vec3 moonAt = normalize(vec3(-.5, .55, -.75)); float m = dot(d, moonAt);
    night += vec3(.75, .85, .95) * smoothstep(.9985, .9989, m) + vec3(.10, .14, .18) * pow(max(m, 0.0), 60.0);
    vec3 sunAt = normalize(vec3(.35, .10, -1.0)); float g = max(dot(d, sunAt), 0.0);
    vec3 day = mix(vec3(.95, .52, .27), vec3(.16, .30, .48), smoothstep(-.02, .5, d.y));
    day += vec3(1.0, .62, .28) * (pow(g, 6.0) * .45 + pow(g, 90.0) * .8) + vec3(4.0, 3.2, 2.0) * smoothstep(.9988, .9993, g);
    float cloud = sin(d.x * 9.0 + sin(d.z * 7.0) * 1.3) * sin(d.y * 42.0 + d.x * 5.0);
    day += vec3(.55, .25, .12) * smoothstep(.45, 1.0, cloud) * smoothstep(.45, .05, d.y) * smoothstep(.0, .06, d.y);
    outColor = vec4(display(mix(night, day, dawn)), 1.0);
}

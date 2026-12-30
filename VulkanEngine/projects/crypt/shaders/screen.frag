#version 450
// The last touch: dark corners, a pulse of red when hunted, warmth when the flame is steady, fine grain against bands.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(push_constant) uniform Push {
    vec4 timeRes; // seconds, strength, width, height
    vec4 params;  // danger, steady, caught
} push;
void main() {
    vec2 c = uv - .5;
    float edge = dot(c, c), danger = push.params.x, caught = push.params.z;
    vec2 shift = c * edge * (.006 + .030 * danger);
    vec3 color = vec3(texture(scene, uv - shift).r, texture(scene, uv).g, texture(scene, uv + shift).b);
    float beat = .75 + .25 * sin(push.timeRes.x * 9.0);
    color *= 1.0 - clamp(edge * (.95 + 1.0 * danger), 0.0, 1.0);
    color = mix(color, vec3(.30, .02, .01), clamp(edge * 1.5 * danger * beat + caught * .18, 0.0, .75));
    color *= mix(vec3(1.0), vec3(1.05, 1.0, .94), push.params.y);
    color += (fract(sin(dot(gl_FragCoord.xy + fract(push.timeRes.x) * 61.0, vec2(12.9898, 78.233))) * 43758.5453) - .5) * .012;
    outColor = vec4(color, 1.0);
}

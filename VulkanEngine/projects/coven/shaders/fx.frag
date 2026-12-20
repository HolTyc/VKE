#version 450

// Coven's "enchanted night" grade, composited over the offscreen scene:
//   * gentle teal-purple color grade with lifted moonlit shadows
//   * slow drifting ground mist (2-octave value noise, screen space)
//   * soft vignette
//   * damage feedback: a red pulse creeping in from the edges
//   * end-of-match tint: green-gold on victory, cold red on defeat
//
// push.timeRes: x = time (s), y = master strength 0..1, z/w = resolution.
// push.params:  x = damage flash 0..1, y = match end (-1 defeat .. +1 victory),
//               z = map (0 enchanted forest, 1 graveyard: greener, mistier).

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uScene;

layout(push_constant) uniform Push {
    vec4 timeRes;
    vec4 params;
} push;

float hash21(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1, 0));
    float c = hash21(i + vec2(0, 1));
    float d = hash21(i + vec2(1, 1));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

void main() {
    float t = push.timeRes.x;
    float strength = push.timeRes.y;
    vec3 c = texture(uScene, vUV).rgb;

    // color grade: cool the shadows, warm the highlights a touch
    float luma = dot(c, vec3(0.299, 0.587, 0.114));
    vec3 graded = mix(c, c * vec3(0.92, 0.98, 1.12) + vec3(0.010, 0.012, 0.030), 0.55);
    graded = mix(graded, graded * vec3(1.05, 1.0, 0.92), smoothstep(0.55, 1.0, luma) * 0.35);

    // drifting mist, denser toward the bottom of the frame; the graveyard's
    // is thicker and sickly green
    float grave = clamp(push.params.z, 0.0, 1.0);
    vec2 mp = vUV * vec2(6.0, 3.5) + vec2(t * 0.05, -t * 0.02);
    float mist = vnoise(mp) * 0.6 + vnoise(mp * 2.7 + 13.7) * 0.4;
    float mistAmt = mist * smoothstep(0.35, 1.0, vUV.y) * (0.10 + 0.08 * grave);
    vec3 mistCol = mix(vec3(0.55, 0.70, 0.85), vec3(0.45, 0.80, 0.55), grave);
    graded += mistCol * mistAmt;
    graded = mix(graded, graded * vec3(0.93, 1.04, 0.94), grave * 0.6);

    // vignette
    vec2 d = vUV - 0.5;
    float vig = 1.0 - dot(d, d) * 0.9;
    graded *= clamp(vig, 0.0, 1.0);

    // damage pulse: red pushes in from the edges
    float edge = smoothstep(0.25, 0.95, length(d) * 1.6);
    graded = mix(graded, vec3(0.55, 0.06, 0.05), edge * clamp(push.params.x, 0.0, 1.0) * 0.8);

    // match end tint
    float end = clamp(push.params.y, -1.0, 1.0);
    if (end > 0.0) graded = mix(graded, graded * vec3(0.9, 1.15, 0.9) + vec3(0.02, 0.05, 0.01), end * 0.5);
    if (end < 0.0) {
        float k = -end;
        float g = dot(graded, vec3(0.299, 0.587, 0.114));
        graded = mix(graded, vec3(g) * vec3(1.15, 0.85, 0.8), k * 0.6);
    }

    // NB: the scene shaders already wrote gamma-encoded color — no extra pow here
    outColor = vec4(mix(c, graded, clamp(strength, 0.0, 1.0)), 1.0);
}

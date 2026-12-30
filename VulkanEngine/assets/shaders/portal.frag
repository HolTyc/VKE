#version 450

layout(location = 0) in vec2 fragAt;
layout(location = 0) out vec4 outColor;

// What the camera sees through the portal, drawn at the same screen position.
layout(set = 2, binding = 0) uniform sampler2D throughPortal;

layout(push_constant) uniform Push {
    mat4 model;
    vec4 albedo; // rgb = rim, a = 1 when there is a view to show
    vec4 params; // x = time
} push;

void main() {
    float t = push.params.x;
    float angle = atan(fragAt.y, fragAt.x);
    float wave = sin(angle * 5.0 + t * 2.3) * 0.5 + sin(angle * 9.0 - t * 3.1) * 0.3 + sin(angle * 14.0 + t * 5.0) * 0.2;
    float r = length(fragAt) + 0.014 * wave;
    // The edge covers only some of a pixel's four samples, which makes it smooth.
    float covered = clamp((0.99 - r) / max(fwidth(r), 1e-5) + 0.5, 0.0, 1.0);
    if (covered <= 0.0) discard;
    gl_SampleMask[0] = (1 << int(covered * 4.0 + 0.5)) - 1;

    vec3 inside;
    if (push.albedo.a > 0.5)
        inside = texelFetch(throughPortal, ivec2(gl_FragCoord.xy), 0).rgb;
    else { // closed: slowly turning smoke in the portal's color
        float smoke = 0.5 + 0.5 * sin(angle * 3.0 + r * 9.0 - t * 1.7 + wave);
        inside = push.albedo.rgb * mix(0.12, 0.4, smoke * r);
    }
    float rim = smoothstep(0.86, 0.96, r);
    float core = smoothstep(0.93, 0.965, r) * (1.0 - smoothstep(0.965, 0.99, r));
    vec3 glow = push.albedo.rgb + core * 0.55;
    outColor = vec4(mix(inside, glow, rim) + push.albedo.rgb * 0.22 * smoothstep(0.7, 0.9, r), 1.0);
}

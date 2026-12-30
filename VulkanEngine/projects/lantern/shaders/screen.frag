#version 450
// The night as a camera would see it: bright warm things bleed into the dark, and the corners fall away.
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D picture;

void main() {
    vec3 color = texture(picture, uv).rgb;
    const vec2 size = vec2(textureSize(picture, 0));
    const float unit = size.y / 720.0;
    vec3 bloom = vec3(0.0);
    float weights = 0.0;
    // A sunflower spiral spreads 40 samples evenly over a disc.
    for (int i = 0; i < 40; ++i) {
        const float r = sqrt((float(i) + 0.5) / 40.0);
        const float a = float(i) * 2.39996;
        const vec3 s = texture(picture, uv + vec2(cos(a), sin(a)) * r * 34.0 * unit / size).rgb;
        const float w = 1.0 - r * 0.8;
        bloom += max(s - vec3(0.6), vec3(0.0)) * w;
        weights += w;
    }
    color += bloom / weights * 1.0;
    const vec2 d = (uv - 0.5) * vec2(1.05, 1.0);
    color *= 1.0 - smoothstep(0.35, 0.95, length(d)) * 0.55;
    outColor = vec4(color, 1.0);
}

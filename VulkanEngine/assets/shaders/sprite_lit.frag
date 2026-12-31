#version 450

layout(set = 0, binding = 0) uniform sampler2D uTexture;
layout(set = 1, binding = 0) uniform sampler2D uLight; // half the size of the screen, or 1x1 white for what glows
layout(location = 0) centroid in vec2 vUV; // never outside the image at its edges
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    // As in sprite_srgb.frag, then multiplied with the light that falls on it.
    vec4 texel = texture(uTexture, vUV);
    vec3 srgb = mix(1.055 * pow(texel.rgb, vec3(1.0 / 2.4)) - 0.055,
                    texel.rgb * 12.92, lessThanEqual(texel.rgb, vec3(0.0031308)));
    vec3 light = texture(uLight, gl_FragCoord.xy * 0.5 / vec2(textureSize(uLight, 0))).rgb;
    outColor = vec4(srgb, texel.a) * vColor;
    outColor.rgb *= pow(max(light, vec3(0.0)), vec3(1.0 / 2.2)); // scripts may set a negative intensity
}

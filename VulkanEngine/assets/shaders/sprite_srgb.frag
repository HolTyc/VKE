#version 450

layout(set = 0, binding = 0) uniform sampler2D uTexture;
layout(location = 0) centroid in vec2 vUV; // never outside the image at its edges
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 outColor;

void main() {
    // VKE's albedo textures are sampled in linear space while the sprite tint
    // and the UNORM swapchain use display colors. Keep art and UI consistent.
    vec4 texel = texture(uTexture, vUV);
    vec3 srgb = mix(1.055 * pow(texel.rgb, vec3(1.0 / 2.4)) - 0.055,
                    texel.rgb * 12.92, lessThanEqual(texel.rgb, vec3(0.0031308)));
    outColor = vec4(srgb, texel.a) * vColor;
}

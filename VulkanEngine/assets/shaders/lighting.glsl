// Fragment shaders only: textures, shadows and the "basic" lighting.
#include "vke.glsl"

layout(set = 2, binding = 0) uniform sampler2D albedoTex;             // 1x1 white if unset
layout(set = 3, binding = 0) uniform sampler2DArrayShadow shadowMaps;
layout(set = 4, binding = 0) uniform sampler2D normalTex;             // 1x1 if unset

// The part of a light that reaches a point, from 0 to 1. N is the surface's
// own normal, not one from a normal map.
float shadow(Light light, vec3 position, vec3 N) {
    float lit = 0.0, rest = 1.0;
    float size = float(textureSize(shadowMaps, 0).x);
    int first = int(light.cone.z) - 1;
    // From the sharpest map to the widest. Each fades into the next one.
    for (int i = first; first >= 0 && i < first + int(light.cone.w); ++i) {
        mat4 m = ubo.shadows[i];
        float texel = 2.0 * (m * vec4(position, 1.0)).w / (length(vec3(m[0][0], m[1][0], m[2][0])) * size);
        vec4 p = m * vec4(position + N * texel * 2.0, 1.0); // off the surface, against speckles
        if (p.w <= 0.0) continue;
        p.xyz /= p.w;
        float edge = max(abs(p.x), abs(p.y));
        if (edge >= 0.98) continue;
        float sum = 0.0;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
                sum += texture(shadowMaps, vec4(p.xy * 0.5 + 0.5 + vec2(x, y) / size, float(i), min(p.z, 1.0)));
        float weight = rest * (1.0 - smoothstep(0.88, 0.98, edge));
        lit += weight * sum / 9.0;
        rest -= weight;
        if (rest < 0.001) break;
    }
    return lit + rest;
}

// Direction to a light, and how much of it arrives without anything between.
float reach(Light l, vec3 position, out vec3 L) {
    if (l.position.w < 0.5) {
        L = normalize(-l.direction.xyz);
        return 1.0;
    }
    vec3 toLight = l.position.xyz - position;
    float dist = length(toLight);
    L = toLight / max(dist, 1e-4);
    float range = max(l.direction.w, 1e-3);
    float atten = clamp(1.0 - (dist * dist) / (range * range), 0.0, 1.0);
    atten *= atten;
    if (l.position.w > 1.5) // spot: fade between inner and outer cone
        atten *= smoothstep(l.cone.y, l.cone.x, dot(-L, normalize(l.direction.xyz)));
    return atten;
}

// Blinn-Phong with all lights and shadows. `surface` is the surface's own
// normal, N the one to light it with. Returns linear color.
vec3 shade(vec3 albedo, vec3 position, vec3 surface, vec3 N) {
    vec3 V = normalize(ubo.camPos.xyz - position);
    vec3 result = ubo.ambient.rgb * albedo;
    for (int i = 0; i < ubo.lightCount; ++i) {
        Light l = ubo.lights[i];
        vec3 L;
        float atten = reach(l, position, L);
        float ndotl = max(dot(N, L), 0.0);
        if (atten * ndotl <= 0.0) continue;
        vec3 H = normalize(L + V);
        float spec = pow(max(dot(N, H), 0.0), max(push.params.x, 1.0)) * push.params.y;
        result += (albedo + vec3(spec)) * ndotl * l.color.rgb * l.color.w * atten * shadow(l, position, surface);
    }
    return result;
}

// Bends N by the model's normal map. Needs no tangents in the mesh.
vec3 bumped(vec3 N, vec3 position, vec2 uv) {
    vec3 dpdx = dFdx(position), dpdy = dFdy(position);
    vec2 dudx = dFdx(uv), dudy = dFdy(uv);
    vec3 texel = texture(normalTex, uv).xyz * 2.0 - 1.0;
    float det = dudx.x * dudy.y - dudy.x * dudx.y;
    if (textureSize(normalTex, 0).x <= 1 || abs(det) < 1e-20) return N;
    vec3 T = (dpdx * dudy.y - dpdy * dudx.y) / det;  // along +u
    vec3 B = -(dpdy * dudx.x - dpdx * dudy.x) / det; // up in the image, against +v
    T = normalize(T - N * dot(N, T));
    B = normalize(B - N * dot(N, B));
    return normalize(T * texel.x + B * texel.y + N * texel.z);
}

// The screen takes display colors (its format is UNORM, so that ImGui colors
// stay exact).
vec3 display(vec3 linear) { return pow(linear, vec3(1.0 / 2.2)); }

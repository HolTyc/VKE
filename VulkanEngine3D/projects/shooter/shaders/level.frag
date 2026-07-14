#version 450

// basic.frag with world-space box mapping: UVs come from the fragment's
// world position projected along the dominant normal axis, so textures tile
// in world units across the map's scaled cube primitives (no stretching).
// push.params.z = tiles per world unit. All three material maps (albedo,
// normal, specular) sample the same box UV; push.emissive adds a flat glow.

layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor;
layout(location = 3) in vec2 fragUV;

layout(location = 0) out vec4 outColor;

struct Light {
    vec4 position;   // xyz = world position, w = type (0 dir, 1 point, 2 spot)
    vec4 color;      // rgb = color, w = intensity
    vec4 direction;  // xyz = forward direction, w = range
    vec4 cone;       // x = cos(innerAngle), y = cos(outerAngle) (spot lights)
};

layout(set = 0, binding = 0) uniform GlobalUBO {
    mat4 view;
    mat4 proj;
    vec4 camPos;
    vec4 ambient;
    Light lights[8];
    int lightCount;
    mat4 shadowViewProj;
    vec4 shadowParams; // x light index, y texel size, z depth bias, w normal bias
} ubo;

layout(set = 0, binding = 1) uniform sampler2DShadow shadowMap;

layout(set = 2, binding = 0) uniform sampler2D albedoTex;
layout(set = 2, binding = 1) uniform sampler2D normalTex;   // tangent-space, linear
layout(set = 2, binding = 2) uniform sampler2D specularTex; // r scales specular

layout(push_constant) uniform Push {
    mat4 model;
    vec4 albedo;
    vec4 params;   // x shininess, y specular, z tiles/world unit, w receives shadows
    vec4 emissive; // rgb = emissive color * intensity, w = normal-map strength
} push;

// Tangent frame from screen-space derivatives (same as basic.frag) — box
// faces are axis-aligned so the derived frame is exact, and mirrored faces
// come out with the right handedness automatically.
vec3 shadingNormal(vec3 N, vec2 uv) {
    vec3 tn = texture(normalTex, uv).xyz * 2.0 - 1.0;
    tn.xy *= push.emissive.w;
    if (dot(tn.xy, tn.xy) < 1e-4) return N;

    vec3 dp1 = dFdx(fragWorldPos);
    vec3 dp2 = dFdy(fragWorldPos);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);

    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;

    float det = max(dot(T, T), dot(B, B));
    if (det <= 0.0) return N;
    float invmax = inversesqrt(det);
    return normalize(mat3(T * invmax, B * invmax, N) * normalize(tn));
}

float shadowVisibility(int lightIndex, vec3 geometricNormal) {
    if (push.params.w < 0.5 || lightIndex != int(ubo.shadowParams.x))
        return 1.0;

    vec3 receiver = fragWorldPos + geometricNormal * ubo.shadowParams.w;
    vec4 clip = ubo.shadowViewProj * vec4(receiver, 1.0);
    if (clip.w <= 0.0)
        return 1.0;

    vec3 projected = clip.xyz / clip.w;
    vec2 uv = projected.xy * 0.5 + 0.5;
    if (projected.z <= 0.0 || projected.z >= 1.0 ||
        any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
        return 1.0;

    float visibility = 0.0;
    float referenceDepth = projected.z - ubo.shadowParams.z;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            visibility += texture(
                shadowMap,
                vec3(uv + vec2(x, y) * ubo.shadowParams.y, referenceDepth));
    return visibility / 9.0;
}

void main() {
    vec3 Ngeo = normalize(fragNormal);

    vec3 an = abs(Ngeo);
    vec2 boxUV;
    if (an.y >= an.x && an.y >= an.z)      boxUV = fragWorldPos.xz;
    else if (an.x >= an.z)                 boxUV = fragWorldPos.zy;
    else                                   boxUV = fragWorldPos.xy;

    vec2 uv = boxUV * push.params.z;
    vec3 albedo = push.albedo.rgb * fragColor * texture(albedoTex, uv).rgb;
    vec3 N = shadingNormal(Ngeo, uv);
    float specStrength = push.params.y * texture(specularTex, uv).r;

    vec3 V = normalize(ubo.camPos.xyz - fragWorldPos);
    vec3 result = ubo.ambient.rgb * albedo;

    for (int i = 0; i < ubo.lightCount; ++i) {
        Light l = ubo.lights[i];
        vec3 L;
        float atten = 1.0;

        if (l.position.w < 0.5) {
            L = normalize(-l.direction.xyz);
        } else {
            vec3 toLight = l.position.xyz - fragWorldPos;
            float dist = length(toLight);
            L = toLight / max(dist, 1e-4);
            float range = max(l.direction.w, 1e-3);
            atten = clamp(1.0 - (dist * dist) / (range * range), 0.0, 1.0);
            atten *= atten;
            if (l.position.w > 1.5)
                atten *= smoothstep(l.cone.y, l.cone.x, dot(-L, normalize(l.direction.xyz)));
        }

        float ndotl = max(dot(N, L), 0.0);
        vec3  H     = normalize(L + V);
        float spec  = pow(max(dot(N, H), 0.0), max(push.params.x, 1.0)) * specStrength;

        vec3 radiance = l.color.rgb * l.color.w * atten *
                        shadowVisibility(i, Ngeo);
        result += (albedo * ndotl + vec3(spec) * ndotl) * radiance;
    }

    result += push.emissive.rgb;

    outColor = vec4(pow(result, vec3(1.0 / 2.2)), push.albedo.a);
}

#version 450

// Dusk sky dome, shaded purely by direction (the dome is centered on the
// arena origin, so `normalize(fragWorldPos)` is stable — stars don't swim
// as the camera walks around). Three layers:
//   * a gradient: warm haze at the horizon -> teal -> deep blue zenith,
//   * the sun: its direction and color are read from the scene's first
//     directional light in the UBO, so the disc always matches the actual
//     lighting (a warm scattering lobe + a bright disc),
//   * a hashed star field that fades in toward the zenith.
// Ignores every other light. Gamma is applied manually (UNORM swapchain).

layout(location = 0) in vec3 fragWorldPos;

layout(location = 0) out vec4 outColor;

struct Light {
    vec4 position;   // xyz = world position, w = type (0 dir, 1 point, 2 spot)
    vec4 color;      // rgb = color, w = intensity
    vec4 direction;  // xyz = forward direction, w = range
    vec4 cone;
};

layout(set = 0, binding = 0) uniform GlobalUBO {
    mat4 view;
    mat4 proj;
    vec4 camPos;
    vec4 ambient;
    Light lights[8];
    int lightCount;
    mat4 shadowViewProj;
    vec4 shadowParams;
} ubo;

layout(push_constant) uniform Push {
    mat4 model;
    vec4 albedo;   // rgb tints the whole sky
    vec4 params;
    vec4 emissive;
} push;

float hash13(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}

void main() {
    vec3 dir = normalize(fragWorldPos);

    // The scene's sun (first directional light); fallback roughly matches
    // the arena's default sun so the sky never renders sunless.
    vec3 sunDir = normalize(vec3(0.48, -0.79, -0.38));
    vec3 sunCol = vec3(1.0, 0.95, 0.85);
    for (int i = 0; i < ubo.lightCount; ++i)
        if (ubo.lights[i].position.w < 0.5) {
            sunDir = normalize(ubo.lights[i].direction.xyz);
            sunCol = ubo.lights[i].color.rgb;
            break;
        }
    vec3 toSun = -sunDir;

    float h = dir.y;
    float horizon = 1.0 - clamp(abs(h) * 2.4, 0.0, 1.0);

    vec3 zenith = vec3(0.030, 0.045, 0.110);
    vec3 midsky = vec3(0.085, 0.120, 0.210);
    vec3 haze   = vec3(0.340, 0.220, 0.185);

    vec3 sky = mix(midsky, zenith, pow(clamp(h, 0.0, 1.0), 0.55));
    sky = mix(sky, haze, horizon * horizon * 0.85);
    sky = mix(sky, vec3(0.035, 0.040, 0.060), clamp(-h * 3.0, 0.0, 1.0));

    // Warm lobe around the sun, strongest near the horizon, plus the disc.
    float s = clamp(dot(dir, toSun), 0.0, 1.0);
    sky += sunCol * vec3(0.55, 0.34, 0.20) * pow(s, 7.0) * (0.35 + 0.45 * horizon);
    sky += sunCol * pow(s, 80.0) * 0.35;
    sky += sunCol * smoothstep(0.99935, 0.99975, s) * 5.0;

    // Stars: one candidate point per cell of a 3D grid over the direction
    // sphere; ~1 in 300 cells holds a star. Fade toward the horizon so the
    // haze band stays clean, and dim inside the sun's glow.
    vec3 p = dir * 160.0;
    vec3 cell = floor(p);
    float rnd = hash13(cell);
    if (rnd > 0.9967) {
        vec3 c = vec3(hash13(cell + 17.1), hash13(cell + 43.7), hash13(cell + 71.3));
        float d = length(fract(p) - 0.5 - (c - 0.5) * 0.5);
        float star = smoothstep(0.30, 0.02, d) * (0.35 + 0.65 * c.x);
        star *= clamp(h * 1.8 - 0.08, 0.0, 1.0) * (1.0 - pow(s, 6.0));
        sky += vec3(0.85, 0.92, 1.0) * star;
    }

    sky *= push.albedo.rgb;
    outColor = vec4(pow(max(sky, 0.0), vec3(1.0 / 2.2)), 1.0);
}

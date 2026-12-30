#version 450
// Everything made of stone, wood and metal: lights and shadows, bumps from the brightness of the texture, and mist.
#extension GL_GOOGLE_include_directive : require
#include "lighting.glsl"
#include "mist.glsl"
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec3 fragColor;
layout(location = 3) in vec2 fragUV;
layout(location = 0) out vec4 outColor;

float heightAt(vec2 uv) { return dot(texture(albedoTex, uv).rgb, vec3(.33)); }

void main() {
    vec3 N = normalize(fragNormal);
    // bumps: how the height changes over the screen, turned into a slope of the surface
    vec3 px = dFdx(fragWorldPos), py = dFdy(fragWorldPos);
    vec2 ux = dFdx(fragUV), uy = dFdy(fragUV);
    float h = heightAt(fragUV), hx = heightAt(fragUV + ux) - h, hy = heightAt(fragUV + uy) - h;
    vec3 r1 = cross(py, N), r2 = cross(N, px);
    float det = dot(px, r1);
    float away = length(ubo.camPos.xyz - fragWorldPos);
    float strength = .05 * clamp(1.0 - away / 14.0, 0.0, 1.0);
    vec3 bumped = normalize(abs(det) * N - sign(det) * strength * (hx * r1 + hy * r2) + N * 1e-9);

    vec3 albedo = fragColor * texture(albedoTex, fragUV).rgb;
    vec3 color = shade(albedo, fragWorldPos, bumped, N);
    outColor = vec4(display(mist(color, fragWorldPos)), push.albedo.a);
}

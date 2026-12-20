#version 450

layout(location = 0) in vec2 world;
layout(location = 0) out vec4 color;
layout(push_constant) uniform Grid {
    mat4 projectionView;
    vec4 centerSize;
    vec4 options;
} grid;

void main() {
    bool is2D = grid.options.x > 0.5;
    vec2 uv = world / grid.centerSize.w;
    vec2 dx = max(fwidth(uv), vec2(0.00001));
    vec2 distancePx = abs(fract(uv + 0.5) - 0.5) / dx;
    float line = 1.0 - smoothstep(0.0, 1.15, min(distancePx.x, distancePx.y));
    vec2 axis = 1.0 - smoothstep(vec2(0.0), vec2(1.6), abs(uv) / dx);
    vec3 ink = mix(vec3(0.56, 0.61, 0.74), vec3(0.95, 0.42, 0.47), axis.y);
    ink = mix(ink, is2D ? vec3(0.31, 0.86, 0.63) : vec3(0.32, 0.63, 1.0), axis.x);
    float fade = is2D ? 1.0 : 1.0 - smoothstep(6.0, 36.0, length(world - grid.centerSize.xy));
    fade *= 1.0 - smoothstep(0.1, 0.6, max(dx.x, dx.y));
    color = vec4(ink, (line * (is2D ? 0.15 : 0.34) + 0.42 * max(axis.x, axis.y)) * fade);
}

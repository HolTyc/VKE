#version 450

layout(location = 0) in vec3 position;
layout(location = 0) out vec2 world;
layout(push_constant) uniform Grid {
    mat4 projectionView;
    vec4 centerSize; // x, y (or z), width, spacing
    vec4 options;    // x is 1 for 2D
} grid;

void main() {
    world = grid.centerSize.xy + position.xz * grid.centerSize.z;
    vec3 p = grid.options.x > 0.5 ? vec3(world, 0) : vec3(world.x, 0, world.y);
    gl_Position = grid.projectionView * vec4(p, 1);
    // Let lines sit on a ground plane at y = 0 while still testing scene depth.
    gl_Position.z -= 0.000002 * gl_Position.w;
}

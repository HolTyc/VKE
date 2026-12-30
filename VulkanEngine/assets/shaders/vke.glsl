// What every shader of a mesh can use. Include it after
//   #extension GL_GOOGLE_include_directive : require
// Older shaders that declare the first two blocks themselves keep working.

struct Light {
    vec4 position;   // xyz = world position, w = type (0 dir, 1 point, 2 spot)
    vec4 color;      // rgb = color, w = intensity
    vec4 direction;  // xyz = forward direction, w = range
    vec4 cone;       // x = cos(innerAngle), y = cos(outerAngle) (spot lights),
                     // z = first shadow map + 1 (0 = none), w = number of maps
};

layout(set = 0, binding = 0) uniform GlobalUBO {
    mat4 view;
    mat4 proj;
    vec4 camPos;
    vec4 ambient;
    Light lights[8]; // the most relevant ones for this object
    int lightCount;
    mat4 shadows[8]; // world to shadow map
} ubo;

layout(push_constant) uniform Push {
    mat4 model;
    vec4 albedo;
    vec4 params; // x = shininess, y = specular strength, z = uv scale, w = alpha below which pixels are left out
} push;

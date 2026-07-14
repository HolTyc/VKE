#version 450

// basic.vert plus linear-blend skinning. Locations 4/5 come from the second
// vertex buffer (SkinVertex); set 1 binding 0 is the per-draw bone palette
// (dynamic UBO offset). The joints[] size must match vke::MAX_JOINTS.

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec2 inUV;
layout(location = 4) in uvec4 inJoints;
layout(location = 5) in vec4 inWeights;

layout(location = 0) out vec3 fragWorldPos;
layout(location = 1) out vec3 fragNormal;
layout(location = 2) out vec3 fragColor;
layout(location = 3) out vec2 fragUV;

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
    vec4 shadowParams;
} ubo;

layout(set = 1, binding = 0) uniform Bones {
    mat4 joints[64];
} bones;

layout(push_constant) uniform Push {
    mat4 model;
    vec4 albedo;
    vec4 params;   // x = shininess, y = specular strength, z = uv scale
    vec4 emissive; // rgb = emissive color * intensity, w = normal-map strength
} push;

void main() {
    mat4 skin = inWeights.x * bones.joints[inJoints.x] +
                inWeights.y * bones.joints[inJoints.y] +
                inWeights.z * bones.joints[inJoints.z] +
                inWeights.w * bones.joints[inJoints.w];

    vec4 worldPos = push.model * (skin * vec4(inPosition, 1.0));
    fragWorldPos  = worldPos.xyz;
    fragNormal    = normalize(mat3(transpose(inverse(push.model))) * (mat3(skin) * inNormal));
    fragColor     = inColor;
    fragUV        = inUV;
    gl_Position   = ubo.proj * ubo.view * worldPos;
}

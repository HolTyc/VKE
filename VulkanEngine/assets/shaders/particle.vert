#version 450
#extension GL_GOOGLE_include_directive : require
#include "vke.glsl"

// Squares that face the camera, one for each particle. Uses the unit plane
// mesh (XZ).
layout(location = 0) in vec3 inPosition;
layout(location = 4) in mat4 inModel; // place and size
layout(location = 8) in vec4 inTint;

layout(location = 0) out vec2 fragAt;
layout(location = 1) out vec4 fragColor;

void main() {
    vec2 corner = vec2(inPosition.x, -inPosition.z);
    vec3 right = vec3(ubo.view[0][0], ubo.view[1][0], ubo.view[2][0]);
    vec3 up = vec3(ubo.view[0][1], ubo.view[1][1], ubo.view[2][1]);
    fragAt = corner * 2.0;
    fragColor = inTint;
    gl_Position = ubo.proj * ubo.view * vec4(inModel[3].xyz + (right * corner.x + up * corner.y) * inModel[0][0], 1.0);
}

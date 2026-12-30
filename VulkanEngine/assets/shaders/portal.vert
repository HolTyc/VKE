#version 450
#extension GL_GOOGLE_include_directive : require
#include "vke.glsl"

// An ellipse in the portal's XY plane. Uses the unit plane mesh (XZ).
layout(location = 0) in vec3 inPosition;
layout(location = 0) out vec2 fragAt; // -1..1 across the opening

// push.albedo: rgb = rim, a = 1 when there is a view to show. params.x = time.
void main() {
    fragAt = vec2(inPosition.x, -inPosition.z) * 2.0;
    gl_Position = ubo.proj * ubo.view * push.model * vec4(inPosition.x, -inPosition.z, 0.0, 1.0);
}
